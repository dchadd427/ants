#include "ants_app/native_lobby.hpp"
#include "ants_app/lobby_directory.hpp"
#include "../test_net/lobby_fixtures.hpp"
#include <filesystem>
#include <fstream>

using Lobby = app::NativeLobby;
using Id = Lobby::Id;

namespace {
class LobbyRecorder final : public app::IRenderer {
  public:
    std::string labels;
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string &, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_text(const std::string &text, int32_t, int32_t, assets::ColorRGBA) override { labels += text; }
    void set_hud_team(uint8_t) override {}
};
} // namespace

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    TEST_CASE("Directory failure is visible, recovery clears it, and private titles stay hidden") {
        Lobby ui;
        LobbyRecorder renderer;
        Lobby::Directory directory;
        directory.error_text = "offline";
        ui.draw(renderer, 1280, 720, directory, nullptr, {}, {}, {}, {});
        ASSERT_TRUE(renderer.labels.find("Directory unavailable") != std::string::npos);
        ASSERT_TRUE(renderer.labels.find("Preview rooms") != std::string::npos);
        renderer.labels.clear();
        directory.error_text.clear();
        Lobby::Card hidden;
        hidden.kind = app::ui_3d::LobbyCardKind::LockedPrivate;
        hidden.room_title = "HIDDEN_TITLE";
        hidden.room_code = "HIDDEN_CODE";
        directory.cards.push_back(hidden);
        ui.draw(renderer, 1920, 1080, directory, nullptr, {}, {}, {}, {});
        ASSERT_TRUE(renderer.labels.find("Directory unavailable") == std::string::npos);
        ASSERT_TRUE(renderer.labels.find("Private room") != std::string::npos);
        ASSERT_TRUE(renderer.labels.find("HIDDEN_") == std::string::npos);
    }
    TEST_END();
    TEST_CASE("The same targets draw and hit at both desktop sizes") {
        for (auto w : {1280, 1920})
            for (bool staging : {false, true}) {
                const int h = w * 9 / 16;
                auto widgets = Lobby::layout(w, h, staging);
                for (size_t i = 0; i < widgets.size(); ++i) {
                    auto b = widgets[i].box;
                    ASSERT_TRUE(b.x >= 0 && b.y >= 0 && b.w > 0 && b.h > 0 && b.right() <= w && b.bottom() <= h);
                    auto hit = Lobby::hit(w, h, staging, b.x + b.w / 2, b.y + b.h / 2);
                    ASSERT_TRUE(hit.id == widgets[i].id && hit.index == widgets[i].index);
                    for (size_t j = 0; j < i; ++j) {
                        auto a = widgets[j].box;
                        ASSERT_TRUE(a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y);
                    }
                }
                ASSERT_TRUE(Lobby::hit(w, h, staging, 0, 0).id == Id::None);
            }
    }
    TEST_END();
    TEST_CASE("Directory parsing, privacy, full rooms and offline errors") {
        std::vector<app::LobbyEntry> entries;
        std::string error;
        ASSERT_TRUE(!app::parse_lobbies_json("offline", entries, &error) && !error.empty());
        ASSERT_TRUE(app::parse_lobbies_json(
            R"({"lobbies":[{"code":"room-2","people":1,"bots":2,"free":1},{"private":true,"code":"secret","title":"private"}]})",
            entries));
        ASSERT_TRUE(entries.size() == 2 && entries[0].bots == 2 && entries[1].code.empty() && entries[1].title.empty());
        Lobby::Card c;
        c.room_code = entries[0].code;
        c.bots = 2;
        c.free_seats = 1;
        ASSERT_TRUE(Lobby::joinable(c));
        c.people = 2;
        ASSERT_TRUE(!Lobby::joinable(c));
        c.people = 1;
        c.kind = app::ui_3d::LobbyCardKind::LiveMatch;
        ASSERT_TRUE(!Lobby::joinable(c));
        c.kind = app::ui_3d::LobbyCardKind::LockedPrivate;
        ASSERT_TRUE(!Lobby::joinable(c));
    }
    TEST_END();
    TEST_CASE("Official biomes and a paired custom elevation file") {
        namespace fs = std::filesystem;
        auto maps = Lobby::discover({"assets/maps", "assets/maps", "tests/data/elevation_sidecar"});
        ASSERT_TRUE(maps.size() >= 3 && maps[0].file == "VOLCANO.LVL" && maps[1].file == "GRANDCANYON.LVL" &&
                    maps[2].file == "ISLANDS.LVL");
        auto dir = fs::temp_directory_path() / ("lobby437-" + std::to_string(SDL_GetPerformanceCounter()));
        ASSERT_TRUE(fs::create_directory(dir));
        for (auto f : {"hill.lVl", "hill.elev.json", "orphan.elev.json", "flat.LVL"})
            std::ofstream(dir / f) << "fixture";
        auto custom = Lobby::discover({dir.string(), dir.string()});
        fs::remove_all(dir);
        ASSERT_TRUE(custom.size() == 2 && custom[0].file == "hill.lVl" && custom[0].badge == "ELEVATED");
    }
    TEST_END();
    TEST_CASE("Create, join, preview isolation, chat filtering and send") {
        Lobby ui;
        ui.enter("test", {}, 0);
        Lobby::Directory directory;
        Lobby::Card c;
        c.room_code = "room-2";
        directory.cards.push_back(c);
        const RoomMsg *room = nullptr;
        auto input = [&](const SDL_Event &event) { return ui.input(event, 1280, 720, directory, room); };
        auto click = [&](Id id) {
            for (auto a : Lobby::layout(1280, 720, ui.preview_room() || room)) {
                if (a.id != id)
                    continue;
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = SDL_BUTTON_LEFT;
                e.button.x = static_cast<float>(a.box.x + 1);
                e.button.y = static_cast<float>(a.box.y + 1);
                input(e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                return input(e);
            }
            return Lobby::Intent{};
        };
        auto type = [&](const char *s) {
            SDL_Event e{};
            e.type = SDL_EVENT_TEXT_INPUT;
            e.text.text = s;
            input(e);
        };
        click(Id::Title);
        type("Acorn");
        click(Id::Visibility);
        auto create = click(Id::Create);
        ASSERT_TRUE(create.id == Id::Create && create.text == "Acorn" && ui.locked);
        ASSERT_TRUE(click(Id::Row).text == "room-2");
        click(Id::Code);
        type("abc234");
        ASSERT_TRUE(click(Id::Join).text == "abc234");
        click(Id::Preview);
        ASSERT_TRUE(click(Id::Row).id == Id::None && ui.preview_room());
        click(Id::Back);
        ASSERT_TRUE(!ui.preview_room());
        click(Id::Preview);
        RoomMsg live;
        room = &live;
        ui.add_map("ONE.LVL");
        ui.add_map("TWO.LVL");
        click(Id::Search);
        type("tw");
        ASSERT_TRUE(click(Id::Map).text == "TWO.LVL");
        click(Id::Chat);
        type("hi\nthere");
        ASSERT_TRUE(click(Id::Send).text == "hithere");
        ui.sent();
        ASSERT_TRUE(click(Id::Send).id == Id::None);
        click(Id::Chat);
        type(std::string(550, 'x').c_str());
        ASSERT_TRUE(click(Id::Send).text.size() == kMaxChatChars);
        ASSERT_TRUE(Lobby::format({1, "Fern", "hello"}) == "Fern   hello");
        ASSERT_TRUE(Lobby::format({255, "", "notice"}) == "Room   notice");
    }
    TEST_END();
    TEST_CASE("Four seats, leader guards, bot cycling and authoritative Ready over loopback") {
        Room r(lobby_room_config(437));
        auto host = r.join_seat("Holly");
        auto guest = join_with(r, page_config("Finch"));
        r.run(200);
        auto &leader = *r.guests[host].lobby;
        auto &peer = *r.guests[guest].lobby;
        ASSERT_TRUE(leader.is_leader() && !peer.is_leader());
        auto snapshot = leader.room();
        PlanMsg plan;
        ASSERT_TRUE(!Lobby::change(plan, peer.room(), {Id::Mode, {}, 0}));
        ASSERT_TRUE(!Lobby::change(plan, snapshot, {Id::Seat, {}, 0}));
        for (auto expected : {PlanKind::Easy, PlanKind::Medium, PlanKind::Hard, PlanKind::Nobody, PlanKind::Open}) {
            ASSERT_TRUE(Lobby::change(plan, snapshot, {Id::Seat, {}, 2}) && plan.plan[2] == expected);
            snapshot.plan = plan.plan;
        }
        ASSERT_TRUE(Lobby::change(plan, snapshot, {Id::Seat, {}, 3}) && leader.request_plan(plan));
        r.run(100);
        ASSERT_TRUE(peer.room().plan[3] == PlanKind::Easy);
        ASSERT_TRUE(!r.host.everyone_ready() && peer.request_ready(true));
        r.run(100);
        ASSERT_TRUE(leader.room().seat_ready(peer.my_seat()) && r.host.everyone_ready());
        ASSERT_TRUE(peer.request_ready(false));
        r.run(100);
        ASSERT_TRUE(!r.host.everyone_ready());
        ASSERT_TRUE(peer.chat("hello"));
        r.run(100);
        ASSERT_TRUE(!leader.chat_log().empty() && leader.chat_log().back().text == "hello");
        ASSERT_TRUE(peer.request_ready(true));
        r.run(100);
        ASSERT_TRUE(leader.request_start());
        r.run(100);
        ASSERT_TRUE(peer.room().starting());
        ClientLobby::Config game;
        game.name = "Finch";
        game.key = peer.key();
        game.want_seat = peer.my_seat();
        const auto playing = join_with(r, game);
        r.run(200);
        ASSERT_TRUE(r.guests[playing].lobby->my_seat() == game.want_seat);
    }
    TEST_END();
    std::cout << g_assert_count << " checks, " << g_test_failures << " failures\n";
    return g_test_failures || !g_test_count ? 1 : 0;
}
