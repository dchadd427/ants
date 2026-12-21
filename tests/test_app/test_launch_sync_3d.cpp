// Unit & end-to-end integration tests for Issue #111:
// Locked 3D Launch-Sync screen ("WAITING FOR PLAYERS TO CONNECT...") replacing the editable C++
// MapSelect3D setup screen whenever launching a multiplayer match from the unified Electron/Web
// Lobby (`--launch-sync` / external lobby handoff) or while a lobby room is starting / loading.

#include "ants_app/application.hpp"
#include "ants_app/launch_sync_3d.hpp"
#include "ants_app/map_select_3d.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_net/lobby.hpp"
#include "ants_net/loopback.hpp"
#include "ants_net/protocol.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    ++g_test_count;
    const int before = g_test_failures;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

ants::app::ApplicationConfig parse_cli(std::vector<std::string> args) {
    std::vector<std::string> full = {"ants"};
    full.insert(full.end(), args.begin(), args.end());
    std::vector<char*> ptrs;
    for (std::string& s : full) ptrs.push_back(s.data());
    ptrs.push_back(nullptr);
    return ants::app::Application::parse_arguments(static_cast<int>(full.size()), ptrs.data());
}

class RecordingRenderer final : public ants::app::IRenderer {
public:
    std::vector<std::string> texts;
    int rect_fills{0};
    std::vector<int32_t> bar_widths;

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void set_origin(int32_t, int32_t) override {}
    void set_alpha_scale(int32_t) override {}
    void fill_rect(int32_t, int32_t, int32_t w, int32_t h, ants::assets::ColorRGBA) override {
        ++rect_fills;
        if (h == 3) bar_widths.push_back(w);
    }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA) override { texts.push_back(text); }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize) override {
        texts.push_back(text);
    }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize, int32_t) override {
        texts.push_back(text);
    }
    void set_hud_team(uint8_t) override {}

    bool has_text(const std::string& exact) const {
        for (const auto& t : texts) {
            if (t == exact) return true;
        }
        return false;
    }
    bool has_text_substr(const std::string& needle) const {
        for (const auto& t : texts) {
            if (t.find(needle) != std::string::npos) return true;
        }
        return false;
    }
    void clear() {
        texts.clear();
        rect_fills = 0;
    }
};

/// Non-owning wrapper around a LoopbackNetwork endpoint so Application::net_link_maker can return unique_ptr<Connection>.
class BorrowedConn final : public ants::net::Connection {
public:
    explicit BorrowedConn(ants::net::Connection* inner) : inner_(inner) {}
    State state() const override { return inner_ ? inner_->state() : State::Closed; }
    bool send(const std::vector<uint8_t>& message) override { return inner_ && inner_->send(message); }
    bool poll(std::vector<uint8_t>& message) override { return inner_ && inner_->poll(message); }
    void close() override { if (inner_) inner_->close(); }

private:
    ants::net::Connection* inner_{nullptr};
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== test_launch_sync_3d ===\n";

    TEST_CASE("CLI parses --launch-sync cleanly alongside online lobby flags and defaults false") {
        const auto plain = parse_cli({"--headless", "--join", "127.0.0.1:4001", "--room", "room-1"});
        ASSERT_TRUE(plain.startup_error.empty());
        ASSERT_FALSE(plain.launch_sync);

        const auto synced = parse_cli({"--headless", "--join", "127.0.0.1:4001", "--room", "room-1",
                                       "--seat", "0", "--launch-sync"});
        ASSERT_TRUE(synced.startup_error.empty());
        ASSERT_TRUE(synced.launch_sync);
        ASSERT_EQ(synced.net_room, std::string("room-1"));
        ASSERT_EQ(synced.net_seat, uint8_t{0});
    } TEST_END();

    TEST_CASE("LaunchSync3DLayout fits cleanly across 960x540, 1280x720, 1920x1080, and 2560x1440 with zero overlap") {
        const std::array<std::pair<int32_t, int32_t>, 4> dims = {{
            {960, 540}, {1280, 720}, {1920, 1080}, {2560, 1440}
        }};
        for (const auto& d : dims) {
            const auto lay = ants::app::ui_3d::LaunchSync3DLayout::compute(d.first, d.second);
            ASSERT_GE(lay.card.x, 0);
            ASSERT_GE(lay.card.y, 0);
            ASSERT_LE(lay.card.right(), d.first);
            ASSERT_LE(lay.card.bottom(), d.second);
            ASSERT_LE(lay.header_bar.bottom(), lay.left_col.y);
            ASSERT_LE(lay.left_col.right(), lay.right_col.x);
            ASSERT_LE(lay.left_col.bottom(), lay.footer_bar.y);
            ASSERT_LE(lay.right_col.bottom(), lay.footer_bar.y);
            ASSERT_LE(lay.preview_well.bottom(), lay.rule_rows[0].y);
            ASSERT_LE(lay.rule_rows[3].bottom(), lay.left_col.bottom() + 4);
            for (size_t i = 0; i < 4; ++i) {
                ASSERT_GT(lay.seat_rows[i].h, 30);
                ASSERT_LE(lay.seat_rows[i].bottom(), lay.right_col.bottom() + 4);
                if (i > 0) {
                    ASSERT_LE(lay.seat_rows[i - 1].bottom(), lay.seat_rows[i].y);
                }
            }
            ASSERT_GE(lay.btn_back.x, lay.footer_bar.x);
            ASSERT_LE(lay.btn_back.right(), lay.footer_bar.right());
        }
    } TEST_END();

    TEST_CASE("LaunchSync3D renders locked map/rules and live Connected/Loading/Bot/Closed seat pills with zero mutation inputs") {
        using namespace ants::app::ui_3d;
        LaunchSync3D ui;
        ui.enter(false);

        LaunchSyncView view{};
        view.stage = LaunchSyncStage::WaitingForPlayers;
        view.room_code = "room-1";
        view.lobby_number = 1u;
        view.map_filename = "TREASURE.LVL";
        view.map_title = "TREASURE";
        view.map_width = 64u;
        view.map_height = 64u;
        view.map_minutes = 12u;
        view.game_mode = 1u;  // 187 Kills
        view.fog_of_war = false;
        view.lighting_preset = ants::app::render3d::LightingPreset::Storm;
        view.seats[0] = {0, "Alice", LaunchSeatStatus::Connected, true, false, true, true, 0, 22};
        view.seats[1] = {1, "BobWeb", LaunchSeatStatus::Loading, false, true, false, false, 0, -1, 55};
        view.seats[2] = {2, "Bot (Hard)", LaunchSeatStatus::BotReady, false, false, false, false, 0, -1};
        view.seats[3] = {3, "", LaunchSeatStatus::Closed, false, false, false, false, 0, -1};
        view.status_detail = "Waiting for BobWeb to finish loading...";
        ui.set_view(view);

        uint32_t conn = 0u, total = 0u;
        LaunchSync3D::count_human_progress(view, conn, total);
        ASSERT_EQ(conn, 1u);
        ASSERT_EQ(total, 2u);

        ants::assets::AssetArchive dummy_archive;
        RecordingRenderer rec;
        ui.render(rec, dummy_archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text_substr("WAITING FOR PLAYERS TO CONNECT"));
        ASSERT_TRUE(rec.has_text("MATCH LOCKED"));
        ASSERT_TRUE(rec.has_text("Lobby #1"));
        ASSERT_TRUE(rec.has_text("TREASURE"));
        ASSERT_TRUE(rec.has_text("187 Kills"));
        ASSERT_TRUE(rec.has_text("Rain Storm"));
        ASSERT_TRUE(rec.has_text("1 / 2 Connected"));
        ASSERT_TRUE(rec.has_text("Alice"));
        ASSERT_TRUE(rec.has_text("BobWeb"));
        ASSERT_TRUE(rec.has_text("Bot (Hard)"));
        ASSERT_TRUE(rec.has_text("Ready 100%"));
        ASSERT_TRUE(rec.has_text("P2"));
        ASSERT_TRUE(rec.has_text("Downloading 55%"));
        ASSERT_TRUE(std::find(rec.bar_widths.begin(), rec.bar_widths.end(), 55) != rec.bar_widths.end());
        ASSERT_TRUE(rec.has_text_substr("Bot"));
        ASSERT_TRUE(rec.has_text("Closed"));
        ASSERT_TRUE(rec.has_text("Back to Lobby"));
        ASSERT_FALSE(rec.has_text("START MATCH"));
        ASSERT_FALSE(rec.has_text("MATCH SETUP"));

        // Clicking anywhere on preview, rules, ambience, or seats does nothing (zero mutations).
        const auto lay = LaunchSync3DLayout::compute(1280, 720);
        ASSERT_FALSE(ui.on_mouse_down(lay.preview_well.x + 12, lay.preview_well.y + 12, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_EQ(ui.on_mouse_up(lay.preview_well.x + 12, lay.preview_well.y + 12, SDL_BUTTON_LEFT, 1280, 720),
                  LaunchSyncAction::None);
        for (const auto& rr : lay.rule_rows) {
            ASSERT_FALSE(ui.on_mouse_down(rr.x + 12, rr.y + 8, SDL_BUTTON_LEFT, 1280, 720));
            ASSERT_EQ(ui.on_mouse_up(rr.x + 12, rr.y + 8, SDL_BUTTON_LEFT, 1280, 720), LaunchSyncAction::None);
        }
        for (const auto& sr : lay.seat_rows) {
            ASSERT_FALSE(ui.on_mouse_down(sr.x + 20, sr.y + 12, SDL_BUTTON_LEFT, 1280, 720));
            ASSERT_EQ(ui.on_mouse_up(sr.x + 20, sr.y + 12, SDL_BUTTON_LEFT, 1280, 720), LaunchSyncAction::None);
        }
        for (SDL_Keycode k : {SDLK_s, SDLK_RETURN, SDLK_KP_ENTER, SDLK_UP, SDLK_DOWN, SDLK_t}) {
            ASSERT_EQ(ui.on_key(k, 0, false), LaunchSyncAction::None);
        }

        // Only Back to Lobby click or Escape triggers BackToLobby.
        ASSERT_TRUE(ui.on_mouse_down(lay.btn_back.x + 16, lay.btn_back.y + 10, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_EQ(ui.on_mouse_up(lay.btn_back.x + 16, lay.btn_back.y + 10, SDL_BUTTON_LEFT, 1280, 720),
                  LaunchSyncAction::BackToLobby);
        ASSERT_EQ(ui.on_key(SDLK_ESCAPE, 0, false), LaunchSyncAction::BackToLobby);
        ASSERT_EQ(ui.on_key(SDLK_ESCAPE, 0, true), LaunchSyncAction::None);
    } TEST_END();

    TEST_CASE("MapSelect3D defense-in-depth locks Ambience/Lighting and closes open dropdown when locked or starting") {
        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps");
        ms.enter(false);
        const auto lay = ms.current_layout(1280, 720);

        // Open Ambience dropdown before lock.
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_lighting.x + 10, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(lay.btn_lighting.x + 10, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_lighting_menu_open());

        // Transitioning lobby_meta_.starting = true closes the open dropdown and blocks re-opening or picking a preset.
        ants::app::ui_3d::LobbyRoomMeta meta{};
        meta.lobby = true;
        meta.starting = true;
        meta.room_code = "room-1";
        ms.set_lobby_room_meta(meta);
        ASSERT_FALSE(ms.is_lighting_menu_open());
        ASSERT_FALSE(ms.on_mouse_down(lay.btn_lighting.x + 10, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_EQ(ms.on_mouse_up(lay.btn_lighting.x + 10, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720).kind,
                  ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_FALSE(ms.is_lighting_menu_open());
        ASSERT_EQ(ms.lighting_preset(), ants::app::render3d::LightingPreset::Day);

        // Also locked via set_locked(true).
        meta.starting = false;
        ms.set_lobby_room_meta(meta);
        ms.set_locked(true);
        ASSERT_FALSE(ms.on_mouse_down(lay.btn_lighting.x + 10, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_FALSE(ms.is_lighting_menu_open());
    } TEST_END();

    TEST_CASE("End-to-end Application + HostLobby: faster Desktop client shows locked LaunchSync3D while slower Web client loads, then enters Playing") {
        ants::net::LoopbackNetwork wire(42u);
        uint32_t now_ms = 1000u;
        wire.set_time(now_ms);

        ants::net::HostLobby::Config hcfg{};
        hcfg.host_seat = ants::net::kNoSeat;
        hcfg.room_code = "room-1";
        hcfg.max_players = 4u;
        hcfg.early_start = true;
        hcfg.leader_starts = true;
        hcfg.lobby_room = true;
        hcfg.hold_ms = 60000u;
        hcfg.start_wait_ms = 60000u;
        hcfg.make_key = [counter = uint8_t{1}](ants::net::SeatKey& out) mutable -> bool {
            out.fill(counter++);
            return true;
        };
        ants::net::HostLobby host(hcfg);

        auto pump_wire = [&](uint32_t step_ms, ants::app::Application* app,
                             ants::net::ClientLobby* c0, ants::net::ClientLobby* c1) {
            now_ms += step_ms;
            wire.set_time(now_ms);
            host.update(now_ms);
            if (c0) c0->update(now_ms);
            if (c1) c1->update(now_ms);
            if (app) app->run_frame_with_delta(static_cast<float>(step_ms) / 1000.0f);
        };

        // 1. Two unified-lobby page clients (Desktop leader seat 0 + Web guest seat 1) set plan & press START.
        auto [p0_c, p0_s] = wire.connect(ants::net::LoopbackNetwork::Link{5u, 0u, 0u, 0u});
        auto [p1_c, p1_s] = wire.connect(ants::net::LoopbackNetwork::Link{5u, 0u, 0u, 0u});
        host.add_connection(p0_s, now_ms);
        host.add_connection(p1_s, now_ms);

        ants::net::ClientLobby::Config c0_cfg{};
        c0_cfg.name = "AliceDesk";
        c0_cfg.want_seat = 0u;
        c0_cfg.room = "room-1";
        c0_cfg.client_kind = ants::net::kClientPage;
        c0_cfg.platform = ants::net::kOsWindows;

        ants::net::ClientLobby::Config c1_cfg{};
        c1_cfg.name = "BobWeb";
        c1_cfg.want_seat = 1u;
        c1_cfg.room = "room-1";
        c1_cfg.client_kind = ants::net::kClientPage;
        c1_cfg.platform = static_cast<uint8_t>(ants::net::kPlatformBrowser | ants::net::kOsWindows);

        ants::net::ClientLobby page0(p0_c, c0_cfg);
        ants::net::ClientLobby page1(p1_c, c1_cfg);
        for (int i = 0; i < 6; ++i) pump_wire(15u, nullptr, &page0, &page1);
        ASSERT_EQ(page0.phase(), ants::net::ClientLobby::Phase::InRoom);
        ASSERT_EQ(page1.phase(), ants::net::ClientLobby::Phase::InRoom);

        ants::net::PlanMsg plan{};
        plan.map_name = "TINY.LVL";
        plan.plan = {ants::net::PlanKind::Open, ants::net::PlanKind::Open,
                     ants::net::PlanKind::Hard, ants::net::PlanKind::Nobody};
        plan.mode = 1u;  // 187 Kills
        plan.fog = false;
        plan.lighting = static_cast<uint8_t>(ants::app::render3d::LightingPreset::Sunset);
        ASSERT_TRUE(page0.request_plan(plan));
        ASSERT_TRUE(page1.request_ready(true));
        for (int i = 0; i < 6; ++i) pump_wire(15u, nullptr, &page0, &page1);
        ASSERT_TRUE(page0.request_start());
        for (int i = 0; i < 6; ++i) pump_wire(15u, nullptr, &page0, &page1);
        ASSERT_TRUE(host.starting());

        const ants::net::SeatKey key0 = page0.key();
        const ants::net::SeatKey key1 = page1.key();
        // Desktop lobby page disconnects cleanly (seat held) while Web lobby page hasn't booted WASM yet.
        wire.cut(p0_c, false);
        for (int i = 0; i < 3; ++i) pump_wire(15u, nullptr, nullptr, &page1);

        // 2. Faster Desktop `ants.exe` launches with `--launch-sync --view 3d` and connects as kClientGame.
        auto [g0_c, g0_s] = wire.connect(ants::net::LoopbackNetwork::Link{5u, 0u, 0u, 0u});
        host.add_connection(g0_s, now_ms);

        ants::app::ApplicationConfig cfg{};
        cfg.headless = true;
        cfg.screenshot_path = "launch_sync_test_unused.png";
        cfg.screenshot_frames = 1000000;
        cfg.skip_intro = true;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        cfg.net_role = ants::app::ApplicationConfig::NetRole::Join;
        cfg.net_room = "room-1";
        cfg.net_seat = 0u;
        cfg.net_seat_key_hex = ants::app::rejoin_key_hex(key0);
        cfg.player_name = "AliceDesk";
        cfg.launch_sync = true;
        cfg.net_link_maker = [g0_ptr = g0_c]() -> std::unique_ptr<ants::net::Connection> {
            return std::make_unique<BorrowedConn>(g0_ptr);
        };

        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(app.state(), ants::app::AppState::MapSelect);
        // Immediately locked from Frame 1 (Connecting phase) -- never flashes editable MapSelect3D!
        ASSERT_TRUE(app.launch_sync_active());
        ASSERT_EQ(app.launch_sync_3d().view().stage, ants::app::ui_3d::LaunchSyncStage::Connecting);

        // Pump until Desktop client receives Welcome + RoomMsg while Web player is still on kClientPage.
        for (int i = 0; i < 8; ++i) pump_wire(15u, &app, nullptr, &page1);
        ASSERT_EQ(app.state(), ants::app::AppState::MapSelect);
        ASSERT_TRUE(app.launch_sync_active());

        const auto& view_wait = app.launch_sync_3d().view();
        ASSERT_EQ(view_wait.stage, ants::app::ui_3d::LaunchSyncStage::WaitingForPlayers);
        ASSERT_EQ(view_wait.map_filename, std::string("TINY.LVL"));
        ASSERT_EQ(view_wait.map_title, std::string("TINY"));
        ASSERT_EQ(view_wait.game_mode, uint8_t{1});
        ASSERT_EQ(view_wait.lighting_preset, ants::app::render3d::LightingPreset::Sunset);
        ASSERT_EQ(view_wait.seats[0].status, ants::app::ui_3d::LaunchSeatStatus::Connected);
        ASSERT_TRUE(view_wait.seats[0].is_local);
        ASSERT_EQ(view_wait.seats[1].status, ants::app::ui_3d::LaunchSeatStatus::Loading);
        ASSERT_TRUE(view_wait.seats[1].is_web);
        ASSERT_EQ(view_wait.seats[2].status, ants::app::ui_3d::LaunchSeatStatus::BotReady);
        ASSERT_EQ(view_wait.seats[3].status, ants::app::ui_3d::LaunchSeatStatus::Closed);

        // Attempt to mutate lighting via apply_map_select_3d_action -- must be blocked!
        ants::app::ui_3d::MapSelect3DAction mutate_light{};
        mutate_light.kind = ants::app::ui_3d::MapSelect3DActionKind::LightingChanged;
        mutate_light.text = "night";
        mutate_light.value = static_cast<uint8_t>(ants::app::render3d::LightingPreset::Night);
        app.apply_map_select_3d_action(mutate_light);
        ASSERT_NE(app.renderer().lighting_preset_3d(), ants::app::render3d::LightingPreset::Night);

        // 3. Slower Web client finishes loading WASM and connects as kClientGame with key1!
        // A keyed loader may report only its own progress and cannot complete the handoff.
        auto [loader, server] = wire.connect(ants::net::LoopbackNetwork::Link{5u, 0u, 0u, 0u});
        host.add_connection(server, now_ms);
        ants::net::HelloMsg hello{};
        hello.room = "room-1";
        hello.name = "BobWeb";
        hello.key = key1;
        hello.client_kind = ants::net::kClientLoader;
        hello.platform = ants::net::kPlatformBrowser;
        loader->send(ants::net::encode(hello));
        for (int i = 0; i < 8; ++i) pump_wire(15u, &app, nullptr, nullptr);
        const auto progress = static_cast<uint8_t>(ants::net::MsgType::LaunchProgress);
        loader->send({progress, 65});
        loader->send({progress, 30});
        loader->send({progress, 100});
        for (int i = 0; i < 8; ++i) pump_wire(15u, &app, nullptr, nullptr);
        ASSERT_EQ(app.launch_sync_3d().view().seats[1].progress, 65);
        ASSERT_FALSE(host.in_game(1));

        auto [g1_c, g1_s] = wire.connect(ants::net::LoopbackNetwork::Link{5u, 0u, 0u, 0u});
        host.add_connection(g1_s, now_ms);
        ants::net::ClientLobby::Config g1_cfg{};
        g1_cfg.name = "BobWeb";
        g1_cfg.want_seat = 1u;
        g1_cfg.room = "room-1";
        g1_cfg.key = key1;
        g1_cfg.client_kind = ants::net::kClientGame;
        g1_cfg.platform = static_cast<uint8_t>(ants::net::kPlatformBrowser | ants::net::kOsWindows);
        ants::net::ClientLobby web_game(g1_c, g1_cfg);
        for (int i = 0; i < 8; ++i) pump_wire(15u, &app, nullptr, &web_game);

        // Both human seats now show Connected!
        const auto& view_both = app.launch_sync_3d().view();
        ASSERT_EQ(view_both.seats[0].status, ants::app::ui_3d::LaunchSeatStatus::Connected);
        ASSERT_EQ(view_both.seats[1].status, ants::app::ui_3d::LaunchSeatStatus::Connected);
        ASSERT_TRUE(host.in_game(0u));
        ASSERT_TRUE(host.in_game(1u));

        // 4. Server starts match -> LoadingMatch -> both clients report Loaded -> Begun -> AppState::Playing!
        uint64_t map_hash = 0u;
        ASSERT_TRUE(ants::net::hash_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TINY.LVL", map_hash));
        ASSERT_TRUE(host.add_bot(2u, "Bot (Hard)"));
        ASSERT_TRUE(host.start(777u, map_hash, now_ms));
        host.host_loaded(true);
        for (int i = 0; i < 6; ++i) pump_wire(15u, &app, nullptr, &web_game);
        ASSERT_EQ(app.launch_sync_3d().view().stage, ants::app::ui_3d::LaunchSyncStage::LoadingMatch);
        web_game.report_loaded(true);
        for (int i = 0; i < 8; ++i) pump_wire(15u, &app, nullptr, &web_game);
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        ASSERT_FALSE(app.launch_sync_active());
    } TEST_END();

    std::cout << "\nResults: " << g_test_count << " test cases, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
