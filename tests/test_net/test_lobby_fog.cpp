// Tests of Fog of War in the room before a match (network protocol 28, docs/PLAY_MATCH_SETUP.md "Fog of War"): the leader's plan sets it, everybody is shown it, a plan with fog and a computer player is refused as a whole with the
// room's own words, the marks of Ready and the plan's other parts are as they were, a new leader and the rematch keep it (N4.65 - N4.67)
#include "lobby_fixtures.hpp"

namespace {

using K = PlanKind;

// What the room and every guest that is in it show of fog: "1" when all show it on, "0" when all show it off, "?" when they disagree
char fog_shown(Room& room) {
    char seen = room.host.room().fog ? '1' : '0';
    for (auto& g : room.guests) {
        if (g.lobby->phase() != ClientLobby::Phase::InRoom) continue;
        if ((g.lobby->room().fog ? '1' : '0') != seen) return '?';
    }
    return seen;
}

PlanMsg fog_plan(const std::array<PlanKind, sim::MAX_PLAYERS>& kinds, bool fog, uint8_t team_a = kNoTeam, uint8_t team_b = kNoTeam, const std::string& map = std::string()) {
    PlanMsg m = plan_of(kinds, team_a, team_b, map);
    m.fog = fog;
    return m;
}

}  // namespace

void run_lobby_fog_tests() {
    TEST_CASE("N4.65 Fog Of War In The Plan (Protocol 28): The Leader's Plan Switches It, Every Guest Is Shown It, A Guest's Plan Does Nothing, The Same Plan Again Changes Nothing, And The Map, The Colors And The Teams Of A Plan Keep What It Says Of Fog") {
        Room room(lobby_room_config(501));
        const size_t ann = room.join_seat("Ann");
        const size_t bob = room.join_seat("Bob");
        room.run(100);
        ASSERT_TRUE(room.guests[ann].lobby->is_leader() && !room.host.fog() && fog_shown(room) == '0');
        // the leader says fog on: the room and both guests show it, and it is use of the room (a change of the plan)
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, true)));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && fog_shown(room) == '1' && room.host.plan_changes() == 1u);
        // the same plan again: nothing changed, nothing is shown, nothing is counted
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, true)));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && room.host.plan_changes() == 1u && room.host.ignored_plans() == 0u);
        // a plan that changes the map, the colors and the teams and keeps fog on is one change, and fog is still on; the same plan with fog off switches it off and nothing else moves
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Nobody, K::Open, K::Open}, true, 0, 2, "SMALL.LVL")));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && room.host.map_name() == "SMALL.LVL" && plan_text(room.host.room()) == "onoo 0+2" && fog_shown(room) == '1' && room.host.plan_changes() == 2u);
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Nobody, K::Open, K::Open}, false, 0, 2, "SMALL.LVL")));
        room.run(100);
        ASSERT_TRUE(!room.host.fog() && fog_shown(room) == '0' && room.host.map_name() == "SMALL.LVL" && plan_text(room.host.room()) == "onoo 0+2" && room.host.plan_changes() == 3u);
        // a guest that does not lead is not heard: the plan with fog is counted as ignored and fog stays as it was
        ASSERT_FALSE(room.guests[bob].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, true)));        // (the client knows it does not lead)
        const std::vector<uint8_t> wish = encode(fog_plan({K::Open, K::Nobody, K::Open, K::Open}, true, 0, 2, "SMALL.LVL"));
        room.guests[bob].client_end->send(wish);
        room.run(100);
        ASSERT_TRUE(!room.host.fog() && fog_shown(room) == '0' && room.host.ignored_plans() == 1u && room.host.plan_changes() == 3u);
        // a plan of protocol 27 (no fog byte) and a fog byte above 1 are no plan at all
        PlanMsg scratch;
        std::vector<uint8_t> old_plan = wish;
        old_plan.pop_back();
        ASSERT_FALSE(decode(old_plan, scratch));
        std::vector<uint8_t> loud = wish;
        loud[loud.size() - 5] = 2;                                                               // (fog byte before empty title, lighting, color mask, countdown)
        ASSERT_FALSE(decode(loud, scratch));
        ASSERT_TRUE(decode(wish, scratch) && scratch.fog);
    } TEST_END();

    TEST_CASE("N4.66 Bots And Fog Of War Mix Cleanly (Issue #74): A Plan With Fog And Bots Is Accepted, And RoomMsg With Fog And Bots Decodes Cleanly") {
        Room room(lobby_room_config(502));
        const size_t ann = room.join_seat("Ann");
        const size_t bob = room.join_seat("Bob");
        room.run(100);
        notices_of(*room.guests[ann].lobby);
        // fog with a Medium bot in Blue, a new map and a team pair: accepted with fair Fog-of-War bots
        auto explored = fog_plan({K::Open, K::Open, K::Medium, K::Open}, true, 0, 2, "SMALL.LVL");
        ASSERT_FALSE(explored.explored_start);
        explored.explored_start = true;
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(explored));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && fog_shown(room) == '1' && plan_text(room.host.room()) == "oomo 0+2" && room.host.map_name() == "SMALL.LVL");
        ASSERT_TRUE(room.host.plan_changes() == 1u && room.host.ignored_plans() == 0u);
        ASSERT_TRUE(notices_of(*room.guests[ann].lobby).empty());
        ASSERT_TRUE(notices_of(*room.guests[bob].lobby).empty());
        ASSERT_TRUE(room.guests[bob].lobby->room().explored_start);
        // Easy and Hard bots work with fog too
        for (const K bot : {K::Easy, K::Hard}) {
            room.run(1000);
            ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({bot, K::Open, K::Open, K::Open}, true)));
            room.run(100);
            ASSERT_TRUE(room.host.fog() && room.host.room().plan[0] == bot);
        }
        room.run(1000);
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Nobody, K::Open, K::Nobody}, true)));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && plan_text(room.host.room()) == "onon -" && notices_of(*room.guests[ann].lobby).empty());
        // adding a bot while fog stays on succeeds cleanly
        room.run(1000);
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Nobody, K::Open, K::Easy}, true)));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && plan_text(room.host.room()) == "onoe -" && notices_of(*room.guests[ann].lobby).empty());
        // switching fog off while keeping the bot also works cleanly
        room.run(1000);
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Nobody, K::Open, K::Easy}, false)));
        room.run(100);
        ASSERT_TRUE(!room.host.fog() && fog_shown(room) == '0' && plan_text(room.host.room()) == "onoe -" && notices_of(*room.guests[ann].lobby).empty());
        room.run(1000);
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Nobody, K::Open, K::Open}, true)));
        room.run(100);
        ASSERT_TRUE(room.host.fog() && fog_shown(room) == '1' && plan_text(room.host.room()) == "onoo -");
        // a Room message with fog and a planned bot round-trips cleanly
        RoomMsg m = room.host.room();
        ASSERT_TRUE(m.fog);
        RoomMsg back;
        ASSERT_TRUE(decode(encode(m), back) && back.fog);
        m.plan[3] = K::Easy;
        m.slots[3].name = "Pip (bot, Easy)";
        ASSERT_TRUE(decode(encode(m), back) && back.fog && back.plan[3] == K::Easy);
        m.fog = false;
        ASSERT_TRUE(decode(encode(m), back) && !back.fog);
    } TEST_END();

    TEST_CASE("N4.67 Fog Of War And The Room Around It: The Marks Of Ready Stay When It Changes, A Plan Is Not Heard While The START Waits, A New Leader Finds It As It Was And Can Switch It, And The Lobby After A Match Has Its Fog Again (Including With Bots)") {
        {   // Ready marks stay; the leader leaves and the next one leads a room that is still in fog
            Room room(lobby_room_config(503));
            const size_t ann = join_with(room, page_config("Ann"));
            room.run(100);
            const size_t bob = join_with(room, page_config("Bob"));
            room.run(100);
            const size_t cat = join_with(room, page_config("Cat"));
            room.run(100);
            ASSERT_TRUE(room.guests[bob].lobby->request_ready(true));
            room.run(100);
            ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, true)));
            room.run(100);
            ASSERT_TRUE(room.host.fog() && room.host.ready(1) && !room.host.ready(2) && fog_shown(room) == '1');          // (the mark of Bob stays)
            room.run(1000);
            ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, false)));
            room.run(100);
            ASSERT_TRUE(!room.host.fog() && room.host.ready(1));
            room.run(1000);
            ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, true)));
            room.run(100);
            ASSERT_TRUE(room.host.fog());
            room.guests[ann].lobby->leave();
            room.run(300);
            ASSERT_TRUE(room.guests[bob].lobby->is_leader() && !room.guests[cat].lobby->is_leader());
            ASSERT_TRUE(room.host.fog() && fog_shown(room) == '1');                                             // (a new leader finds the room's rules as they were)
            room.run(1000);
            ASSERT_FALSE(room.guests[cat].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, false)));
            ASSERT_TRUE(room.guests[bob].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, false)));
            room.run(100);
            ASSERT_TRUE(!room.host.fog() && fog_shown(room) == '0');
        }
        {   // while the START waits nobody changes the plan (fog included)
            Room room(lobby_room_config(504));
            const size_t ann = join_with(room, page_config("Ann"));
            room.run(100);
            const size_t bob = join_with(room, page_config("Bob"));
            room.run(100);
            ASSERT_TRUE(room.guests[bob].lobby->request_ready(true));
            room.run(100);
            ASSERT_TRUE(room.guests[ann].lobby->request_start());
            room.run(100);
            ASSERT_TRUE(room.host.starting());
            ASSERT_TRUE(room.guests[ann].lobby->request_plan(fog_plan({K::Open, K::Open, K::Open, K::Open}, true)));        // (the client sends it; the room does not hear it)
            room.run(100);
            ASSERT_TRUE(!room.host.fog() && fog_shown(room) == '0');
        }
        {   // the rematch: the lobby that follows a match keeps the match's fog, including with bots (Issue #74)
            Room room(lobby_room_config(505), false);
            Rematch r;
            r.map_name = "TINY.LVL";
            r.plan = {K::Open, K::Open, K::Nobody, K::Open};
            r.fog = true;
            r.people.push_back(Rematch::Person{0, "Ann", key_with(1), 1, static_cast<uint8_t>(kPlatformBrowser | kOsMacos)});
            r.people.push_back(Rematch::Person{1, "Bob", key_with(2), 2, static_cast<uint8_t>(kPlatformBrowser | kOsWindows)});
            ASSERT_TRUE(room.host.reopen(r, room.now));
            ASSERT_TRUE(room.host.fog() && room.host.room().fog && plan_text(room.host.room()) == "oono -");
            Room with_fog_bot(lobby_room_config(506), false);
            Rematch with_bot = r;
            with_bot.plan[3] = K::Hard;
            ASSERT_TRUE(with_fog_bot.host.reopen(with_bot, with_fog_bot.now));
            ASSERT_TRUE(with_fog_bot.host.fog() && !with_fog_bot.host.any_reserved() && plan_text(with_fog_bot.host.room()) == "oonh -");
        }
    } TEST_END();
}
