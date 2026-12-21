// Tests of the dedicated game server: mid-match bot takeover (RoomSpec::bot_takeover, --bot-takeover, the control key "bot_takeover"; docs/BOT_TAKEOVER.md). A person's seat that is gone for good is played on by a
// bot that the referee runs instead of being dropped: no Drop is sealed, the seat's orders are the bot's from then on, and every client, the recording and its replay stay hash for hash with the referee.
#include "server_fixtures.hpp"

namespace {

// The lines that the room itself said to this player in the match (a Chat from kRoomSender)
std::vector<std::string> room_notices(const std::vector<net::ChatMsg>& chats) {
    std::vector<std::string> out;
    for (const net::ChatMsg& m : chats) {
        if (m.sender == net::kRoomSender && !m.team) out.push_back(m.text);
    }
    return out;
}

bool said(const std::vector<net::ChatMsg>& chats, const std::string& text) {
    const std::vector<std::string> lines = room_notices(chats);
    return std::find(lines.begin(), lines.end(), text) != lines.end();
}

RoomSpec takeover_spec(const std::string& code, uint8_t players, ai::Level level = ai::Level::Medium) {
    RoomSpec s = spec_of(code, players);
    s.bot_takeover = true;
    s.takeover_level = level;
    return s;
}

ReplayConfig takeover_replays(const char* tag) {
    ReplayConfig c;
    c.dir = (fs::path(temp_dir_for(tag)) / "replays").string();
    c.game_version = "v0.0.0-test";
    c.build_id = "abc123";
    c.min_free_bytes = 0;
    return c;
}

const RoomStatus::Bot* bot_of(const RoomStatus& s, uint8_t seat) {
    for (const RoomStatus::Bot& b : s.bots) {
        if (b.seat == seat) return &b;
    }
    return nullptr;
}

// The match to its end, and the grace after it (a client that runs a few turns behind has run the last one)
void play_out(World& w, const std::string& code) {
    for (int guard = 0; guard < 4000 && w.status(code).state == RoomState::Running; ++guard) w.run(250);
    w.run(Room::kGraceMs + 500);
}

}  // namespace

void run_takeover_tests() {
    TEST_CASE("S3.380 Bot Takeover Is Off By Default And Never Mixes With Fog Of War: A Person Who Leaves Is Dropped As Before (The Engine Drops The Seat, The Match Of Two Ends At Once, No Bot, No Notice, No New Key In The Status JSON); A Room That Asks For It With Fog Drops The Seat The Same Way") {
        ASSERT_FALSE(RoomSpec{}.bot_takeover);
        ASSERT_FALSE(ServerLimits{}.bot_takeover);
        {
            World w;
            ASSERT_FALSE(w.mgr.default_spec().bot_takeover);
            ASSERT_TRUE(w.mgr.create_room(spec_of("TO-OFF", 2), w.now).ok);
            Client& ann = w.connect("Ann", "TO-OFF", 0);
            Client& bob = w.connect("Bob", "TO-OFF", 1);
            w.run(kPre + 3000);
            ASSERT_TRUE(w.status("TO-OFF").state == RoomState::Running && w.status("TO-OFF").ticks > 20u);
            bob.session->leave();
            w.run(1500);
            const RoomStatus s = w.status("TO-OFF");
            ASSERT_TRUE(s.state == RoomState::Finished && s.reason == "the match ended");      // (one side left: the drop decided the match, as it always did)
            ASSERT_TRUE(s.taken_over == 0 && s.bots.empty() && !s.bot_takeover && s.takeover_level.empty() && !s.bot_controller);
            ASSERT_TRUE(ann.sim.is_player_dropped(1));
            ASSERT_TRUE(room_notices(ann.chats).empty());
            const ctl::JsonValue j = status_to_json(s);
            ASSERT_TRUE(j.find("bot_takeover") == nullptr && j.find("taken_over_seats") == nullptr);
        }
        {
            World w;
            RoomSpec spec = takeover_spec("TO-FOG", 2);
            spec.fog = true;
            ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
            Client& ann = w.connect("Ann", "TO-FOG", 0);
            Client& bob = w.connect("Bob", "TO-FOG", 1);
            w.run(kPre + 3000);
            ASSERT_TRUE(w.status("TO-FOG").state == RoomState::Running);
            bob.session->leave();
            w.run(1500);
            const RoomStatus s = w.status("TO-FOG");
            ASSERT_TRUE(s.state == RoomState::Finished && s.taken_over == 0 && s.bots.empty() && s.bot_takeover);
            ASSERT_TRUE(ann.sim.is_player_dropped(1) && room_notices(ann.chats).empty());
        }
    } TEST_END();

    TEST_CASE("S3.381 A Person Leaves A Match Of Two And A Bot Takes The Seat Over: No Drop (Every Engine Keeps The Seat), \"Bot (Hard) took over Bob (Red)\" To The Other Person, The Bot Of The Room's Level Plays (Its Orders In The Turns), The Status And Its JSON Say So, The Match Runs To Its End With The Person's Game And The Referee At The Same Hash, And The Kept Replay Plays Out To That Hash With The Seat Never Dropped") {
        World w;
        std::string why;
        ASSERT_TRUE(w.mgr.enable_replays(takeover_replays("takeover-replay"), false, why));
        ASSERT_TRUE(w.mgr.create_room(takeover_spec("TO-ON", 2, ai::Level::Hard), w.now).ok);
        Client& ann = w.connect("Ann", "TO-ON", 0);
        Client& bob = w.connect("Bob", "TO-ON", 1);
        ann.record_hashes = true;
        w.run(kPre + 4000);
        RoomStatus s = w.status("TO-ON");
        ASSERT_TRUE(s.state == RoomState::Running && s.ticks > 40u && s.bot_takeover && s.takeover_level == "hard" && s.taken_over == 0u && !s.bot_controller);
        const uint32_t left_at = s.turns;
        bob.session->leave();
        w.run(1000);
        s = w.status("TO-ON");
        ASSERT_TRUE(s.state == RoomState::Running);                                         // (a match of two goes on: the seat was not dropped)
        ASSERT_EQ(s.taken_over, uint8_t{0x2});
        ASSERT_EQ(s.bots.size(), size_t{1});
        ASSERT_TRUE(s.bots[0].seat == 1 && s.bots[0].takeover && !s.bots[0].fill && s.bots[0].kind == "standard" && s.bots[0].level == "hard");
        ASSERT_TRUE(s.names[1] == "Bob" && s.bot_controller);                               // (the seat keeps its person's name)
        ASSERT_FALSE(ann.sim.is_player_dropped(1));
        ASSERT_TRUE(said(ann.chats, "Bot (Hard) took over Bob (Red)"));
        ASSERT_EQ(room_notices(ann.chats).size(), size_t{1});
        {
            const ctl::JsonValue j = status_to_json(s);
            ASSERT_TRUE(j.find("bot_takeover") != nullptr && j.get("bot_takeover").str() == "hard");
            ASSERT_TRUE(j.get("taken_over_seats").size() == 1u && j.get("taken_over_seats").at(0).as_int_or(-1) == 1);
            ASSERT_TRUE(j.get("bots").size() == 1u && j.get("bots").at(0).get("takeover").as_bool_or(false));
        }
        w.run(10000);
        s = w.status("TO-ON");
        ASSERT_TRUE(s.state == RoomState::Running && s.bot_decisions > 0u && s.drops_by_state == 0u);       // the bot looks at the match, and the person's game agrees with the referee at every hashed turn
        ASSERT_FALSE(ann.session->desynced());
        play_out(w, "TO-ON");
        s = w.status("TO-ON");
        ASSERT_TRUE(s.state == RoomState::Finished && s.reason == "the match ended" && s.drops_by_state == 0);
        ASSERT_TRUE(s.referee_hash != 0u && ann.hash_at.count(s.ticks) == 1u && ann.hash_at[s.ticks] == s.referee_hash);
        ASSERT_FALSE(ann.sim.is_player_dropped(1));
        const RoomRow* row = row_of(s, 1);
        ASSERT_TRUE(row != nullptr && row->name == "Bob");
        // the replay: the turns that were sealed, the bot's orders for seat 1 among them, play out on a fresh engine to the referee's hash, and the seat was never dropped
        ASSERT_TRUE(s.replay_kept);
        std::vector<uint8_t> bytes;
        replay::Replay rep;
        ASSERT_TRUE(w.mgr.replay_store()->read(s.replay_file, bytes) && replay::decode(bytes.data(), bytes.size(), rep, why));
        ASSERT_EQ(rep.final_hash, s.referee_hash);
        ASSERT_EQ(rep.head.names[1], std::string("Bob"));
        size_t bot_orders = 0;
        for (const replay::TimedCommand& c : rep.commands) {
            if (c.command.issuer == 1 && c.turn > left_at + 60u) ++bot_orders;                  // (long after the person's last order could have been sealed: the bot's)
            ASSERT_FALSE(c.command.type == sim::CommandType::Drop);
        }
        ASSERT_TRUE(bot_orders > 0u);
        assets::LevelData level;
        ASSERT_TRUE(replay::load_map(rep.head, maps_dir(), level, why));
        const replay::Outcome played = replay::play(rep, level);
        ASSERT_TRUE(played.ran && played.ok && played.complete && played.hash == s.referee_hash && played.hashes_checked > 5u);
        ASSERT_EQ(played.dropped_mask & 0x2, 0);                                            // (a taken-over seat is not an abandoned one)
    } TEST_END();

    TEST_CASE("S3.382 Bot Takeover In A Room That Holds Seats: A Lost Link Is Held, Never Taken (The Match Pauses As Before); A Player Who Comes Back Before The Vote Keeps The Seat; Once The Vote Drops The Held Seat A Bot Takes It Over, The Match Goes On, The Old Key Is Told \"Dropped\", And The Survivor Ends At The Referee's Hash") {
        {   // came back in time: no takeover
            RWorld w;
            RoomSpec spec = held_spec("TO-RC1", 2);
            spec.bot_takeover = true;
            ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
            w.connect("Ann", "TO-RC1", 0);
            RClient& bob = w.connect("Bob", "TO-RC1", 1);
            w.run(6000);
            ASSERT_TRUE(w.status("TO-RC1").state == RoomState::Running);
            bob.reconnects = false;
            w.cut(bob);
            w.run(4000);
            RoomStatus s = w.status("TO-RC1");
            ASSERT_TRUE(s.paused && s.absent.size() == 1u && s.taken_over == 0u && s.bots.empty());
            bob.reconnects = true;
            ASSERT_TRUE(w.until([&]() { return !w.status("TO-RC1").paused; }, 8000));
            w.run(3000);
            s = w.status("TO-RC1");
            ASSERT_TRUE(s.state == RoomState::Running && s.rejoins == 1u && s.taken_over == 0u && s.bots.empty() && !s.bot_controller);
        }
        {   // the vote drops the held seat: a bot takes it over
            RWorld w;
            RoomSpec spec = held_spec("TO-RC2", 2);
            spec.bot_takeover = true;
            ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
            RClient& ann = w.connect("Ann", "TO-RC2", 0);
            RClient& bob = w.connect("Bob", "TO-RC2", 1);
            ann.record_hashes = true;
            w.run(6000);
            ASSERT_TRUE(w.status("TO-RC2").state == RoomState::Running);
            bob.reconnects = false;
            w.cut(bob);
            w.run(32500);                                                                    // 30 s away in all: the vote opens
            RoomStatus s = w.status("TO-RC2");
            ASSERT_TRUE(s.paused && s.vote_seat == 1 && s.taken_over == 0 && s.bots.empty());       // (held, not taken: the seat may still come back)
            ASSERT_TRUE(ann.session->vote(1, true));
            w.run(3000);
            s = w.status("TO-RC2");
            ASSERT_TRUE(s.state == RoomState::Running && !s.paused && s.drops_by_vote == 1u);
            ASSERT_EQ(s.taken_over, uint8_t{0x2});
            ASSERT_TRUE(bot_of(s, 1) != nullptr && bot_of(s, 1)->takeover && bot_of(s, 1)->level == "medium");
            ASSERT_FALSE(ann.sim.is_player_dropped(1));
            ASSERT_TRUE(said(ann.chats, "Bot (Medium) took over Bob (Red)"));
            const uint32_t after_vote = s.ticks;
            w.run(8000);
            s = w.status("TO-RC2");
            ASSERT_TRUE(s.ticks > after_vote + 100u && s.bot_decisions > 0u && s.absent.empty());
            bob.reconnects = true;                                                           // the old key: the seat is the bot's now
            ASSERT_TRUE(w.until([&]() { return bob.lost; }, 10000));
            ASSERT_TRUE(bob.was_rejected && bob.rejected == net::RejectReason::Dropped);
            ASSERT_EQ(w.status("TO-RC2").taken_over, uint8_t{0x2});
            w.play_to_the_end("TO-RC2");
            s = w.status("TO-RC2");
            ASSERT_TRUE(s.state == RoomState::Finished && s.drops_by_state == 0u);
            ASSERT_TRUE(ann.hash_at.count(s.ticks) == 1u && ann.hash_at[s.ticks] == s.referee_hash);
            ASSERT_FALSE(ann.session->desynced());
        }
    } TEST_END();

    TEST_CASE("S3.383 Two People Leave In The Same Pass And Both Seats Are Taken Over (Two Notices, Two Bots); When The Last Person Leaves Nobody Takes The Seat: The Room Ends \"everybody left\" At Once, Leaves No Match Of Bots Alone Running, And Is Forgotten After Its Keep Time") {
        World w;
        RoomSpec spec = takeover_spec("TO-ALL", 3);
        spec.keep_ms = 2000;
        ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
        Client& ann = w.connect("Ann", "TO-ALL", 0);
        Client& bob = w.connect("Bob", "TO-ALL", 1);
        Client& cat = w.connect("Cat", "TO-ALL", 2);
        w.run(kPre + 3000);
        ASSERT_TRUE(w.status("TO-ALL").state == RoomState::Running);
        bob.session->leave();
        cat.session->leave();
        w.run(1000);
        RoomStatus s = w.status("TO-ALL");
        ASSERT_TRUE(s.state == RoomState::Running && s.taken_over == 0x6u && s.bots.size() == 2u);
        ASSERT_TRUE(said(ann.chats, "Bot (Medium) took over Bob (Red)") && said(ann.chats, "Bot (Medium) took over Cat (Blue)"));
        ASSERT_TRUE(!ann.sim.is_player_dropped(1) && !ann.sim.is_player_dropped(2));
        w.run(5000);
        s = w.status("TO-ALL");
        ASSERT_TRUE(s.state == RoomState::Running && s.drops_by_state == 0u && s.bot_decisions > 0u);
        ASSERT_FALSE(ann.session->desynced());
        ann.session->leave();                                                                // the last person: dropped as before, and the room is over
        w.run(500);
        s = w.status("TO-ALL");
        ASSERT_TRUE(s.state == RoomState::Finished && s.reason == "everybody left");
        ASSERT_EQ(s.taken_over, uint8_t{0x6});
        const uint32_t ticks_at_end = s.ticks;
        w.run(1000);
        ASSERT_EQ(w.status("TO-ALL").ticks, ticks_at_end);                                  // (nothing runs on)
        w.run(3000);
        RoomStatus gone;
        ASSERT_FALSE(w.mgr.status("TO-ALL", gone, w.now));                                   // (forgotten after its keep time, like any room)
    } TEST_END();

    TEST_CASE("S3.384 What Never Triggers A Takeover: A Connection That Is No Seat (A Hello For The Running Match, Turned Away, Then Gone) And The Room's Own Bot; A Person Who Leaves Before The First Turn (The Countdown) Is Taken Over And The Match Starts With The Bot, In Step With The Remaining Person") {
        World w;
        RoomSpec spec = takeover_spec("TO-SPEC", 3);
        spec.bots = {ai::BotSpec{2, "standard", ai::Level::Medium}};
        ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
        Client& ann = w.connect("Ann", "TO-SPEC", 0);
        Client& bob = w.connect("Bob", "TO-SPEC", 1);
        for (uint32_t t = 0; t < 3000 && w.status("TO-SPEC").state != RoomState::Running; t += 10) w.run(10);
        ASSERT_TRUE(w.status("TO-SPEC").state == RoomState::Running && w.status("TO-SPEC").ticks == 0);
        Client& eve = w.connect("Eve", "TO-SPEC");                                          // a watcher at the door: the match runs, so it is turned away
        w.run(500);
        ASSERT_TRUE(eve.lobby->phase() == net::ClientLobby::Phase::Rejected);
        eve.end->close();
        w.run(500);
        RoomStatus s = w.status("TO-SPEC");
        ASSERT_TRUE(s.taken_over == 0u && s.bots.size() == 1u && !s.bots[0].takeover && s.bots[0].seat == 2);
        ASSERT_TRUE(room_notices(ann.chats).empty());
        bob.session->leave();                                                                // still in the 5 s before the first turn
        w.run(500);
        s = w.status("TO-SPEC");
        ASSERT_TRUE(s.state == RoomState::Running && s.taken_over == 0x2u && s.bots.size() == 2u && s.ticks == 0u);
        ASSERT_TRUE(bot_of(s, 1) != nullptr && bot_of(s, 1)->takeover && !bot_of(s, 2)->takeover);
        ASSERT_TRUE(said(ann.chats, "Bot (Medium) took over Bob (Red)"));
        w.run(kPre + 8000);
        s = w.status("TO-SPEC");
        ASSERT_TRUE(s.state == RoomState::Running && s.ticks > 100u && s.drops_by_state == 0u && s.bot_decisions > 0u);
        ASSERT_FALSE(ann.session->desynced() || ann.sim.is_player_dropped(1));
    } TEST_END();

    TEST_CASE("S3.385 The Rematch After A Takeover: A Lobby Room's Match That Its Rules End Reserves No Seat For The Person Whose Seat A Bot Took Over (They Left), Only For The People Who Played It To The End") {
        ServerLimits l;
        l.demo_rooms = 4;
        l.demo_lobbies = 3;
        l.demo_map = "TINY.LVL";
        l.demo_maps = {"TINY.LVL", "SMALL.LVL"};
        l.bot_takeover = true;
        World w(l);
        ASSERT_TRUE(w.mgr.default_spec().bot_takeover);
        const std::string code = "rmto0001";
        Client& pia = w.connect_page("Pia", code, lobby_block_of());
        Client& bob = w.connect_page("Bob", code, lobby_block_of());
        Client& cat = w.connect_page("Cat", code, lobby_block_of());
        w.run(300);
        ASSERT_TRUE(pia.lobby->is_leader() && bob.lobby->my_seat() == 1 && cat.lobby->my_seat() == 2);
        net::PlanMsg plan;
        plan.map_name = "SMALL.LVL";
        plan.plan = {net::PlanKind::Open, net::PlanKind::Open, net::PlanKind::Open, net::PlanKind::Nobody};
        plan.seat_teams = sim::pack_pair_2v2(0, 2);                                          // Pia and Cat one side, Bob the other
        ASSERT_TRUE(pia.lobby->request_plan(plan));
        w.run(300);
        w.pages_ready();
        ASSERT_TRUE(pia.lobby->request_start());
        w.run(300);
        const net::SeatKey kp = pia.lobby->key();
        const net::SeatKey kb = bob.lobby->key();
        const net::SeatKey kc = cat.lobby->key();
        pia.end->close();
        bob.end->close();
        cat.end->close();
        w.connect_game("Pia", code, kp);
        Client& bob_game = w.connect_game("Bob", code, kb);
        Client& cat_game = w.connect_game("Cat", code, kc);
        for (uint32_t t = 0; t < 8000 && w.status(code).state != RoomState::Running; t += 10) w.run(10);
        ASSERT_TRUE(w.status(code).state == RoomState::Running);
        w.run(kPre + 3000);
        cat_game.session->leave();                                                           // Cat goes: a bot plays her seat on
        w.run(1000);
        ASSERT_EQ(w.status(code).taken_over, uint8_t{0x4});
        sim::Command q;                                                                      // Bob quits: one other side is left, so the rules end the match
        q.type = sim::CommandType::Quit;
        q.issuer = 1;
        ASSERT_TRUE(bob_game.session->submit(q));
        for (int i = 0; i < 400 && w.status(code).state == RoomState::Running; ++i) w.run(10);
        const RoomStatus end = w.ended(code);
        ASSERT_TRUE(end.state == RoomState::Finished && end.reason == "the match ended" && end.taken_over == 0x4u);
        RoomStatus lobby;
        ASSERT_TRUE(w.mgr.status(code, lobby, w.now) && lobby.lobby && lobby.state == RoomState::Waiting && lobby.reopened);
        ASSERT_EQ(lobby.reserved, uint8_t{0});                                                        // post-match lobby never locks seats; Cat (taken over) has no return affinity
        w.next_key = kc;
        Client& cat_back = w.connect_page("Cat", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(cat_back.lobby->phase() == net::ClientLobby::Phase::InRoom && !net::key_matches(cat_back.lobby->key(), kc));
    } TEST_END();

    TEST_CASE("S3.386 The Control Interface's \"bot_takeover\": true (The Server's Level), false, Or A Level; Anything Else Is Refused; Left Out It Is The Server's Own Setting") {
        World w;
        const auto parse = [](const std::string& text, RoomSpec& spec, std::string& error) {
            ctl::JsonValue body;
            std::string why;
            if (!ctl::parse_json(text, body, &why)) return false;
            return spec_from_json(body, spec, error);
        };
        RoomSpec spec = w.mgr.default_spec();
        std::string error;
        ASSERT_TRUE(parse("{\"map\": \"TINY.LVL\", \"bot_takeover\": \"easy\"}", spec, error));
        ASSERT_TRUE(spec.bot_takeover && spec.takeover_level == ai::Level::Easy);
        spec = w.mgr.default_spec();
        ASSERT_TRUE(parse("{\"map\": \"TINY.LVL\", \"bot_takeover\": true}", spec, error));
        ASSERT_TRUE(spec.bot_takeover && spec.takeover_level == ai::Level::Medium);
        ASSERT_TRUE(parse("{\"map\": \"TINY.LVL\", \"bot_takeover\": false}", spec, error));
        ASSERT_FALSE(spec.bot_takeover);
        spec = w.mgr.default_spec();
        ASSERT_TRUE(parse("{\"map\": \"TINY.LVL\"}", spec, error));
        ASSERT_FALSE(spec.bot_takeover);
        for (const char* bad : {"\"nightmare\"", "1", "null", "[]"}) {
            spec = w.mgr.default_spec();
            error.clear();
            ASSERT_FALSE(parse(std::string("{\"map\": \"TINY.LVL\", \"bot_takeover\": ") + bad + "}", spec, error));
            ASSERT_TRUE(error.find("bot_takeover") != std::string::npos);
        }
        ServerLimits l;
        l.bot_takeover = true;
        l.takeover_level = ai::Level::Hard;
        World hard(l);
        spec = hard.mgr.default_spec();
        ASSERT_TRUE(spec.bot_takeover && spec.takeover_level == ai::Level::Hard);
        ASSERT_TRUE(parse("{\"map\": \"TINY.LVL\", \"bot_takeover\": true}", spec, error));
        ASSERT_TRUE(spec.bot_takeover && spec.takeover_level == ai::Level::Hard);          // (true keeps the server's level)
    } TEST_END();
}
