// Tests of the players' maps in a match of the network (src/ants_app/application_maps.cpp, include/ants_app/map_fetch.hpp): a headless Application joins a room whose map its maps folder does not hold (the
// web build's case), a fake MapFetcher plays the page's part (web/map_files.js is checked by tests/scripts/web_map_files_check.js), and the other machine is a bare NetGame over loopback sockets. The
// match must not load before the file is here, must not start for a machine that cannot have it or has another file, and must be the same match on both machines when it does.
#include "ants_app/application.hpp"
#include "ants_app/map_fetch.hpp"
#include "ants_net/netgame.hpp"
#include "ants_net/protocol.hpp"
#include "ants_net/tcp.hpp"
#include "ants_replay/replay.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "../common/test_assert.hpp"

#if defined(_WIN32)
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

using namespace ants;
using namespace ants::app;
namespace fs = std::filesystem;

static int g_test_count = 0;
static int g_test_failures = 0;
static int g_assert_count = 0;

// A match of the network shows the predicted engine (net::Prediction), whose work has a budget of the thread's CPU time: a test process on a busy machine that goes over it loses the prediction for ten
// seconds, and the screen's engine changes under the test. That is no part of what these tests are about (the budget has tests of its own: test_prediction RP7.x, test_netgame N3.30): no budget here.
static const bool g_prediction_has_no_budget_here = (ants::net::NetGame::default_prediction_budget_ns() = UINT64_MAX, true);

inline void run_test_case(const std::string& name, const std::function<void()>& fn) {
    // ANTS_TEST_FILTER=text runs only the cases whose title contains the text (for working on one test and for mutation runs; the suite as run_tests.sh runs it has no filter)
    if (const char* filter = std::getenv("ANTS_TEST_FILTER")) {
        if (name.find(filter) == std::string::npos) return;
    }
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(100) << name.substr(0, 100) << " ... " << std::flush;
    const int prev = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == prev) std::cout << "PASS\n";
}

namespace {

const char* const kCommunity = "Test Players Map (1).lvl";               // a name with spaces and brackets, as the community's have

// Two folders in a place of this process alone: the host's (the originals and the players' map) and the application's (the originals only, what the web build's file system holds)
class Folders {
public:
    Folders() {
        std::random_device entropy;
        for (int attempt = 0; attempt < 1000 && root_.empty(); ++attempt) {
            char suffix[16];
            std::snprintf(suffix, sizeof suffix, "%06x", static_cast<unsigned>(entropy() & 0xFFFFFFu));
            const fs::path candidate = fs::temp_directory_path() / ("ants_map_fetch_" + std::to_string(static_cast<long>(getpid())) + "_" + suffix);
            std::error_code ec;
            if (fs::create_directory(candidate, ec) && !ec) root_ = candidate;
        }
        if (root_.empty()) return;
        std::error_code ec;
        fs::create_directories(host(), ec);
        fs::create_directories(guest(), ec);
        const fs::path originals = fs::path(ORIGINAL_ASSETS_DIR) / "Maps";
        for (fs::directory_iterator it(originals, ec), end; !ec && it != end; it.increment(ec)) {
            fs::copy_file(it->path(), host() / it->path().filename(), ec);
            fs::copy_file(it->path(), guest() / it->path().filename(), ec);
        }
        fs::copy_file(originals / "SMALL.LVL", host() / kCommunity, ec);
        fs::copy_file(originals / "GAUNTLET.LVL", elsewhere(), ec);       // another file, for the test that serves the wrong one
    }
    ~Folders() {
        std::error_code ec;
        if (!root_.empty()) fs::remove_all(root_, ec);
    }
    Folders(const Folders&) = delete;
    Folders& operator=(const Folders&) = delete;
    bool ok() const { return !root_.empty() && fs::exists(host() / kCommunity); }
    fs::path host() const { return root_ / "host"; }
    fs::path guest() const { return root_ / "guest"; }
    fs::path elsewhere() const { return root_ / "other.lvl"; }

private:
    fs::path root_;
};

// The page's part: asked for a map, it says Pending for `delay` polls, then copies the host's file (or another) into the folder, or fails
class FakeFetcher final : public MapFetcher {
public:
    FakeFetcher(fs::path source, int delay) : source_(std::move(source)), delay_(delay) {}
    struct Ask {
        std::string folder;
        std::string name;
        uint64_t hash;
    };
    std::vector<Ask> asks;
    int polls = 0;
    std::string fail;                                   // not empty: every map fails with this text
    bool hold = false;                                  // true: Pending however long it is asked (the file is on its way)

    void request(const std::string& folder, const std::string& name, uint64_t hash) override {
        asks.push_back(Ask{folder, name, hash});
        if (hash != 0) left_ = delay_;
    }
    Status status(const std::string& name) override {
        ++polls;
        Status s;
        if (hold) return s;
        if (left_ > 0) {
            --left_;
            return s;
        }
        if (!fail.empty()) {
            s.state = State::Failed;
            s.message = fail;
            return s;
        }
        std::error_code ec;
        fs::copy_file(source_, fs::path(asks.back().folder) / name, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            s.state = State::Failed;
            s.message = "no copy";
            return s;
        }
        s.state = State::Ready;
        return s;
    }

private:
    fs::path source_;
    int delay_;
    int left_ = 0;
};

// The other machine: a simulation and a NetGame, loading from its own folder
struct Peer {
    sim::SimulationEngine sim;
    net::NetGame net{sim};
    uint32_t now{1000};
    fs::path folder;
    int starts = 0;
    int cancels = 0;
    bool fail_load = false;                 // true: this machine reports that it cannot load (the room cancels the start for everybody)
    Peer() { net.set_discovery(0); }
    void update() {
        net.update(now);
        for (const auto& ev : net.take_events()) {
            if (ev.type == net::NetGame::Event::Type::Cancelled) ++cancels;
            if (ev.type != net::NetGame::Event::Type::StartRequested) continue;
            ++starts;
            const net::StartMsg& s = net.start_info();
            assets::LevelData level;
            uint64_t hash = 0;
            const std::string path = (folder / s.map_name).string();
            const bool ok = !fail_load && level.load_lvl(path) && net::hash_file(path, hash) && hash == s.map_hash;
            if (ok) {
                sim.set_fog_of_war_enabled(s.fog);
                sim.set_game_mode(s.game_mode());
                sim.init(level, s.seed, s.roster);
                sim::apply_start_teams(sim, s.teams());
            }
            net.report_loaded(ok);
        }
    }
};

struct Duo {
    Application& app;
    Peer& peer;
    void step(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 10) {
            app.pump_network(0.010f);
            app.update_simulation(0.010f);
            peer.now += 10;
            peer.update();
            std::this_thread::sleep_for(std::chrono::microseconds(300));
        }
    }
    bool until(const std::function<bool()>& cond, uint32_t max_ms) {
        for (uint32_t t = 0; t < max_ms; t += 10) {
            if (cond()) return true;
            step(10);
        }
        for (int i = 0; i < 2000 && !cond(); ++i) {       // the game clock is virtual but the sockets are real: a late kernel gets real time, with the game clock standing still
            app.pump_network(0.0f);
            peer.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return cond();
    }
};

// The host (a bare machine, Alice, seat 0) holds a room on `map`; the application joins as Bob with `fetcher` and the guest folder as its maps folder. True once both are in the room.
bool join_room(Application& app, Peer& host, Duo*& duo, std::unique_ptr<Duo>& owner, const Folders& dirs, std::unique_ptr<FakeFetcher> fetcher, const std::string& map) {
    host.folder = dirs.host();
    if (!host.net.host(0, "Alice", true)) return false;
    host.net.set_map(map);
    ApplicationConfig cfg;
    cfg.headless = true;
    cfg.start_in_map_select = true;
    cfg.lan_port = 0;
    cfg.maps_dir = dirs.guest().string();
    cfg.net_role = ApplicationConfig::NetRole::Join;
    cfg.net_address = "127.0.0.1";
    cfg.net_port = host.net.listen_port();
    cfg.player_name = "Bob";
    app.set_map_fetcher(std::move(fetcher));
    if (!app.init(cfg)) return false;
    owner = std::make_unique<Duo>(Duo{app, host});
    duo = owner.get();
    return duo->until([&]() { return app.net()->phase() == net::NetGame::Phase::Room && host.net.can_start() && app.net()->room().map_name == map; }, 8000);
}

bool start(Peer& host, const std::string& map, uint32_t seed = 77) {
    uint64_t hash = 0;
    return net::hash_file((host.folder / map).string(), hash) && host.net.start_match(seed, hash);
}

uint64_t hash_of(const fs::path& file) {
    uint64_t h = 0;
    net::hash_file(file.string(), h);
    return h;
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== The players' maps in a match of the network ===\n";

    TEST_CASE("MF1.1 A map that the folder does not hold is asked for as soon as the room names it, then again with the Start's hash; the match loads when the file is here and is the host's match") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        Application app;
        Peer host;
        std::unique_ptr<Duo> owner;
        Duo* duo = nullptr;
        auto fake = std::make_unique<FakeFetcher>(dirs.host() / kCommunity, 40);
        FakeFetcher* fetcher = fake.get();
        ASSERT_TRUE(join_room(app, host, duo, owner, dirs, std::move(fake), kCommunity));
        ASSERT_FALSE(fetcher->asks.empty());                                          // (ahead of the Start: the room's map, no hash yet)
        ASSERT_EQ(fetcher->asks.front().name, std::string(kCommunity));
        ASSERT_EQ(fetcher->asks.front().hash, 0u);
        ASSERT_EQ(fetcher->asks.front().folder, dirs.guest().string());
        const size_t before = fetcher->asks.size();
        duo->step(300);
        ASSERT_EQ(fetcher->asks.size(), before);                                       // (once, not once a frame)
        ASSERT_FALSE(fs::exists(dirs.guest() / kCommunity));
        ASSERT_TRUE(start(host, kCommunity));
        ASSERT_TRUE(duo->until([&]() { return fetcher->asks.size() > before; }, 4000));
        ASSERT_EQ(fetcher->asks.back().hash, hash_of(dirs.host() / kCommunity));         // (the Start's hash, for the page to check)
        duo->step(100);
        ASSERT_TRUE(app.state() != AppState::Playing && app.net()->phase() == net::NetGame::Phase::Loading);       // (the file is not here yet: the machine waits, the host waits for it)
        ASSERT_TRUE(duo->until([&]() { return app.state() == AppState::Playing && host.net.phase() == net::NetGame::Phase::Playing; }, 8000));
        ASSERT_EQ(host.cancels, 0);
        ASSERT_TRUE(fs::exists(dirs.guest() / kCommunity));
        for (int i = 0; i < 400 && app.sim().current_tick() != host.sim.current_tick(); ++i) duo->step(10);
        ASSERT_EQ(app.sim().current_tick(), host.sim.current_tick());
        ASSERT_TRUE(app.sim().state_hash() == host.sim.state_hash());                   // the same match
        app.shutdown();
    } TEST_END();

    TEST_CASE("MF1.2 A map that cannot be had does not start for that machine: the start is cancelled for everybody, the reason is on the status line, and the next START tries again") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        Application app;
        Peer host;
        std::unique_ptr<Duo> owner;
        Duo* duo = nullptr;
        auto fake = std::make_unique<FakeFetcher>(dirs.host() / kCommunity, 5);
        FakeFetcher* fetcher = fake.get();
        fetcher->fail = "The map is not on the server (it may have been taken off).";
        ASSERT_TRUE(join_room(app, host, duo, owner, dirs, std::move(fake), kCommunity));
        ASSERT_TRUE(start(host, kCommunity));
        ASSERT_TRUE(duo->until([&]() { return host.cancels > 0 && app.net()->phase() == net::NetGame::Phase::Room; }, 8000));
        ASSERT_TRUE(app.state() != AppState::Playing);
        ASSERT_TRUE(host.net.phase() == net::NetGame::Phase::Room);
        ASSERT_EQ(app.net()->status_text(), fetcher->fail);                              // (the page's words, not "not found on your computer")
        ASSERT_FALSE(fs::exists(dirs.guest() / kCommunity));
        // the network comes back: the leader's next START is the retry (the fetcher is asked again, with the hash)
        fetcher->fail.clear();
        const size_t asked = fetcher->asks.size();
        duo->step(2500);                                                                  // (the room backs off a moment after a cancel)
        ASSERT_TRUE(start(host, kCommunity));
        ASSERT_TRUE(duo->until([&]() { return app.state() == AppState::Playing && host.net.phase() == net::NetGame::Phase::Playing; }, 10000));
        ASSERT_GT(fetcher->asks.size(), asked);
        app.shutdown();
    } TEST_END();

    TEST_CASE("MF1.3 A file that is not the host's is never played: the hash of the Start decides, whatever the page said") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        Application app;
        Peer host;
        std::unique_ptr<Duo> owner;
        Duo* duo = nullptr;
        auto fake = std::make_unique<FakeFetcher>(dirs.elsewhere(), 3);                  // (says Ready, but wrote another map under the name)
        ASSERT_TRUE(join_room(app, host, duo, owner, dirs, std::move(fake), kCommunity));
        ASSERT_TRUE(start(host, kCommunity));
        ASSERT_TRUE(duo->until([&]() { return host.cancels > 0 && app.net()->phase() == net::NetGame::Phase::Room; }, 8000));
        ASSERT_TRUE(app.state() != AppState::Playing);
        ASSERT_TRUE(host.net.phase() == net::NetGame::Phase::Room);
        app.shutdown();
    } TEST_END();

    TEST_CASE("MF1.4 A map of the folder (an original) is loaded at once and the fetcher is never asked") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        Application app;
        Peer host;
        std::unique_ptr<Duo> owner;
        Duo* duo = nullptr;
        auto fake = std::make_unique<FakeFetcher>(dirs.host() / kCommunity, 40);
        FakeFetcher* fetcher = fake.get();
        ASSERT_TRUE(join_room(app, host, duo, owner, dirs, std::move(fake), "TINY.LVL"));
        ASSERT_TRUE(start(host, "TINY.LVL"));
        ASSERT_TRUE(duo->until([&]() { return app.state() == AppState::Playing && host.net.phase() == net::NetGame::Phase::Playing; }, 8000));
        ASSERT_TRUE(fetcher->asks.empty());
        ASSERT_EQ(fetcher->polls, 0);
        app.shutdown();
    } TEST_END();

    TEST_CASE("MF1.5 A start that is cancelled while the file is on its way is dropped: the machine is back in the room, and the file that arrives afterwards is not polled, loaded or recorded") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        Application app;
        Peer host;
        std::unique_ptr<Duo> owner;
        Duo* duo = nullptr;
        auto fake = std::make_unique<FakeFetcher>(dirs.host() / kCommunity, 0);
        FakeFetcher* fetcher = fake.get();
        ASSERT_TRUE(join_room(app, host, duo, owner, dirs, std::move(fake), kCommunity));
        fetcher->hold = true;
        host.fail_load = true;                                                            // the other machine cannot load: a real Cancel
        ASSERT_TRUE(start(host, kCommunity));
        ASSERT_TRUE(duo->until([&]() { return fetcher->asks.back().hash != 0; }, 20000));      // this machine has the Start (it asked with the hash) and waits for the file
        ASSERT_TRUE(duo->until([&]() { return app.net()->phase() == net::NetGame::Phase::Room; }, 30000));       // the other machine's failed load cancelled it: back in the room
        duo->step(200);
        const int polls = fetcher->polls;
        fetcher->hold = false;                                                            // the file is here now, too late
        duo->step(500);
        ASSERT_EQ(fetcher->polls, polls);                                                 // (the wait was dropped: nobody asks any more)
        ASSERT_TRUE(app.state() != AppState::Playing);
        ASSERT_TRUE(app.recorder() == nullptr);
        ASSERT_EQ(app.sim().current_tick(), 0u);
        ASSERT_TRUE(app.net()->phase() == net::NetGame::Phase::Room);
        app.shutdown();
    } TEST_END();


    TEST_CASE("MF2.1 The head of a recording names the map as tests/data/replay_head.hex holds it byte for byte (the page reads the map and its hash from there before the game starts: tests/scripts/web_map_files_check.js reads the same file)") {
        replay::Replay r;
        r.head.game_version = "v0.0.0";
        r.head.build_id = "test";
        r.head.venue = "network game";
        r.head.map_name = kCommunity;
        r.head.map_hash = 0x0123456789ABCDEFull;
        r.head.seed = 5;
        r.head.roster = 0x03;
        r.head.names[0] = "Ann";
        r.head.names[1] = "Bob";
        std::string error;
        const std::vector<uint8_t> bytes = replay::encode(r, error);
        ASSERT_FALSE(bytes.empty());
        std::string hex;
        for (const uint8_t b : bytes) {
            char two[3];
            std::snprintf(two, sizeof two, "%02x", static_cast<unsigned>(b));
            hex += two;
        }
        if (std::getenv("ANTS_WRITE_REPLAY_HEAD") != nullptr) std::cout << hex << "\n";       // the file again after the layout changed: redirect this output to tests/data/replay_head.hex (the first line is the header)
        std::ifstream in(std::string(TEST_DATA_DIR) + "/replay_head.hex");
        std::string line, last;
        while (std::getline(in, line)) {
            if (!line.empty() && line[0] != '#') last = line;
        }
        ASSERT_EQ(last, hex);
    } TEST_END();

    // =========================================================================
    // MF3.x: Native Desktop HttpMapFetcher + --map-server / --map-cache Tests
    // =========================================================================

    TEST_CASE("MF3.1 URL parsing, ws(s)->http(s) derivation, percent encoding, and --map-server/--map-cache CLI flags") {
        HttpBaseUrl parsed{};
        std::string why;
        ASSERT_TRUE(parse_http_base_url("https://beta.playants.org", parsed, why));
        ASSERT_TRUE(parsed.tls);
        ASSERT_EQ(parsed.host, std::string("beta.playants.org"));
        ASSERT_EQ(parsed.port, 443u);
        ASSERT_EQ(parsed.base_path, std::string(""));

        ASSERT_TRUE(parse_http_base_url("http://127.0.0.1:8080/sub/", parsed, why));
        ASSERT_FALSE(parsed.tls);
        ASSERT_EQ(parsed.host, std::string("127.0.0.1"));
        ASSERT_EQ(parsed.port, 8080u);
        ASSERT_EQ(parsed.base_path, std::string("/sub"));

        ASSERT_FALSE(parse_http_base_url("ftp://example.com", parsed, why));
        ASSERT_FALSE(parse_http_base_url("http://user:pass@example.com", parsed, why));
        ASSERT_FALSE(parse_http_base_url("https://example.com/path?query=1", parsed, why));

        ASSERT_EQ(derive_map_server_url("wss://beta.playants.org/ws"), std::string("https://beta.playants.org"));
        ASSERT_EQ(derive_map_server_url("ws://127.0.0.1:8080/ws"), std::string("http://127.0.0.1:8080"));
        ASSERT_EQ(derive_map_server_url("ws://localhost:3000/ws"), std::string("http://localhost:3000"));
        ASSERT_EQ(percent_encode_uri_segment("Test Players Map (1).lvl"), std::string("Test%20Players%20Map%20%281%29.lvl"));

        {
            char arg0[] = "ants";
            char arg1[] = "--map-server";
            char arg2[] = "http://127.0.0.1:8080";
            char arg3[] = "--map-cache";
            char arg4[] = "/tmp/my_cache";
            char* av[] = {arg0, arg1, arg2, arg3, arg4};
            const ApplicationConfig cfg = Application::parse_arguments(5, av);
            ASSERT_TRUE(cfg.startup_error.empty());
            ASSERT_EQ(cfg.map_server_url, std::string("http://127.0.0.1:8080"));
            ASSERT_EQ(cfg.map_cache_dir, std::string("/tmp/my_cache"));
        }
        {
            char arg0[] = "ants";
            char arg1[] = "--map-server";
            char arg2[] = "ftp://invalid.host";
            char* av[] = {arg0, arg1, arg2};
            const ApplicationConfig cfg = Application::parse_arguments(3, av);
            ASSERT_FALSE(cfg.startup_error.empty());
        }
    } TEST_END();

    // Helper mini loopback HTTP/1.1 server for deterministic native HttpMapFetcher tests
    struct LoopbackHttpServer {
        struct Route {
            int status{200};
            std::vector<uint8_t> body;
            bool chunked{false};
        };
        std::unique_ptr<net::TcpListener> listener;
        std::atomic<bool> stop{false};
        std::thread thread;
        std::unordered_map<std::string, Route> routes;
        std::atomic<int> hits{0};

        bool start() {
            listener = net::TcpListener::listen(0, true);
            if (!listener) return false;
            thread = std::thread([this]() {
                while (!stop.load()) {
                    auto stream = listener->accept_stream();
                    if (!stream) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                        continue;
                    }
                    hits.fetch_add(1);
                    std::string req;
                    std::array<uint8_t, 2048> buf{};
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                    while (std::chrono::steady_clock::now() < deadline && req.find("\r\n\r\n") == std::string::npos) {
                        const long n = stream->recv(buf.data(), buf.size());
                        if (n > 0) req.append(reinterpret_cast<const char*>(buf.data()), static_cast<size_t>(n));
                        else if (n < 0) break;
                        else std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    std::string target;
                    const size_t sp1 = req.find(' ');
                    if (sp1 != std::string::npos) {
                        const size_t sp2 = req.find(' ', sp1 + 1u);
                        if (sp2 != std::string::npos) target = req.substr(sp1 + 1u, sp2 - sp1 - 1u);
                    }
                    std::vector<uint8_t> resp;
                    const auto it = routes.find(target);
                    if (it == routes.end()) {
                        const std::string hdr = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found";
                        resp.assign(hdr.begin(), hdr.end());
                    } else if (it->second.chunked) {
                        const std::string hdr = "HTTP/1.1 " + std::to_string(it->second.status) +
                                                " OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
                        resp.assign(hdr.begin(), hdr.end());
                        const auto& b = it->second.body;
                        size_t off = 0u;
                        while (off < b.size()) {
                            const size_t chunk = std::min<size_t>(257u, b.size() - off);
                            char szbuf[32];
                            std::snprintf(szbuf, sizeof(szbuf), "%zx\r\n", chunk);
                            resp.insert(resp.end(), szbuf, szbuf + std::strlen(szbuf));
                            resp.insert(resp.end(), b.begin() + static_cast<std::ptrdiff_t>(off),
                                        b.begin() + static_cast<std::ptrdiff_t>(off + chunk));
                            resp.push_back('\r');
                            resp.push_back('\n');
                            off += chunk;
                        }
                        const char end_chunk[] = "0\r\n\r\n";
                        resp.insert(resp.end(), end_chunk, end_chunk + 5);
                    } else {
                        const std::string hdr = "HTTP/1.1 " + std::to_string(it->second.status) +
                                                " OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " +
                                                std::to_string(it->second.body.size()) + "\r\nConnection: close\r\n\r\n";
                        resp.assign(hdr.begin(), hdr.end());
                        resp.insert(resp.end(), it->second.body.begin(), it->second.body.end());
                    }
                    size_t sent = 0u;
                    while (sent < resp.size() && std::chrono::steady_clock::now() < deadline) {
                        const long w = stream->send(resp.data() + sent, resp.size() - sent);
                        if (w > 0) sent += static_cast<size_t>(w);
                        else if (w < 0) break;
                        else std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    stream->close();
                }
            });
            return true;
        }

        void shutdown() {
            stop.store(true);
            if (thread.joinable()) thread.join();
            listener.reset();
        }
        ~LoopbackHttpServer() { shutdown(); }
    };

    auto read_file_bytes = [](const fs::path& p) -> std::vector<uint8_t> {
        std::ifstream in(p, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };

    auto wait_fetcher = [](MapFetcher& f, const std::string& name, int max_ms = 5000) -> MapFetcher::Status {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(max_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            const auto st = f.status(name);
            if (st.state != MapFetcher::State::Pending) return st;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return f.status(name);
    };

    TEST_CASE("MF3.2 Native HttpMapFetcher downloads Content-Length & chunked maps, verifies FNV-1a hash, rejects bad hash/404/traversal, writes atomically") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        const std::vector<uint8_t> map_bytes = read_file_bytes(dirs.host() / kCommunity);
        const std::vector<uint8_t> wrong_bytes = read_file_bytes(dirs.elsewhere());
        ASSERT_FALSE(map_bytes.empty());
        ASSERT_FALSE(wrong_bytes.empty());
        const uint64_t expected_hash = net::hash_bytes(map_bytes.data(), map_bytes.size());

        LoopbackHttpServer srv;
        srv.routes["/maps/files/" + percent_encode_uri_segment(kCommunity)] = {200, map_bytes, false};
        srv.routes["/maps/files/ChunkedMap.lvl"] = {200, map_bytes, true};
        srv.routes["/maps/files/BadHash.lvl"] = {200, wrong_bytes, false};
        ASSERT_TRUE(srv.start());

        const std::string base_url = "http://127.0.0.1:" + std::to_string(srv.listener->port());
        ASSERT_TRUE(make_native_map_fetcher("http://beta.playants.org") == nullptr);  // remote cleartext http:// refused
        auto fetcher = make_native_map_fetcher(base_url);
        ASSERT_TRUE(fetcher != nullptr);

        const fs::path cache_dir = dirs.guest().parent_path() / "nested_cache" / "maps_cache";
        ASSERT_FALSE(fs::exists(cache_dir));

        // 1. Valid Content-Length download + hash check + atomic write (auto-creates cache_dir)
        fetcher->request(cache_dir.string(), kCommunity, expected_hash);
        const auto st1 = wait_fetcher(*fetcher, kCommunity);
        ASSERT_EQ(static_cast<int>(st1.state), static_cast<int>(MapFetcher::State::Ready));
        ASSERT_TRUE(fs::exists(cache_dir / kCommunity));
        ASSERT_EQ(hash_of(cache_dir / kCommunity), expected_hash);
        // Zero leftover .tmp.* / .tmp_* files in cache dir
        for (const auto& ent : fs::directory_iterator(cache_dir)) {
            const std::string fn = ent.path().filename().string();
            ASSERT_TRUE(fn.rfind(".tmp.", 0) != 0);
            ASSERT_TRUE(fn.rfind(".tmp_", 0) != 0);
        }

        // 2. Chunked Transfer-Encoding download
        fetcher->request(cache_dir.string(), "ChunkedMap.lvl", expected_hash);
        const auto st2 = wait_fetcher(*fetcher, "ChunkedMap.lvl");
        ASSERT_EQ(static_cast<int>(st2.state), static_cast<int>(MapFetcher::State::Ready));
        ASSERT_EQ(hash_of(cache_dir / "ChunkedMap.lvl"), expected_hash);

        // 3. Hash mismatch rejected cleanly (file NOT written to cache)
        fetcher->request(cache_dir.string(), "BadHash.lvl", expected_hash);
        const auto st3 = wait_fetcher(*fetcher, "BadHash.lvl");
        ASSERT_EQ(static_cast<int>(st3.state), static_cast<int>(MapFetcher::State::Failed));
        ASSERT_FALSE(fs::exists(cache_dir / "BadHash.lvl"));

        // 4. 404 Not Found fails cleanly
        fetcher->request(cache_dir.string(), "MissingMap.lvl", expected_hash);
        const auto st4 = wait_fetcher(*fetcher, "MissingMap.lvl");
        ASSERT_EQ(static_cast<int>(st4.state), static_cast<int>(MapFetcher::State::Failed));
        ASSERT_FALSE(fs::exists(cache_dir / "MissingMap.lvl"));

        // 5. Path traversal & invalid names rejected immediately without hitting server
        const int hits_before = srv.hits.load();
        fetcher->request(cache_dir.string(), "../escape.lvl", 0u);
        ASSERT_EQ(static_cast<int>(fetcher->status("../escape.lvl").state), static_cast<int>(MapFetcher::State::Failed));
        fetcher->request(cache_dir.string(), "sub/map.lvl", 0u);
        ASSERT_EQ(static_cast<int>(fetcher->status("sub/map.lvl").state), static_cast<int>(MapFetcher::State::Failed));
        fetcher->request(cache_dir.string(), "notamap.txt", 0u);
        ASSERT_EQ(static_cast<int>(fetcher->status("notamap.txt").state), static_cast<int>(MapFetcher::State::Failed));
        ASSERT_EQ(srv.hits.load(), hits_before);

        fetcher.reset();
        srv.shutdown();
    } TEST_END();

    TEST_CASE("MF3.3 End-to-end desktop net_load_match downloads community map into map_cache_dir via --map-server without touching maps_dir") {
        Folders dirs;
        ASSERT_TRUE(dirs.ok());
        const std::vector<uint8_t> map_bytes = read_file_bytes(dirs.host() / kCommunity);
        ASSERT_FALSE(map_bytes.empty());

        LoopbackHttpServer srv;
        srv.routes["/maps/files/" + percent_encode_uri_segment(kCommunity)] = {200, map_bytes, false};
        ASSERT_TRUE(srv.start());

        const fs::path cache_dir = dirs.guest().parent_path() / "desktop_maps_cache";
        Peer host;
        host.folder = dirs.host();
        ASSERT_TRUE(host.net.host(0, "Alice", true));
        host.net.set_map(kCommunity);

        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        cfg.lan_port = 0;
        cfg.maps_dir = dirs.guest().string();
        cfg.map_cache_dir = cache_dir.string();
        cfg.map_server_url = "http://127.0.0.1:" + std::to_string(srv.listener->port());
        cfg.net_role = ApplicationConfig::NetRole::Join;
        cfg.net_address = "127.0.0.1";
        cfg.net_port = host.net.listen_port();
        cfg.player_name = "Bob";
        ASSERT_TRUE(app.init(cfg));

        Duo duo{app, host};
        ASSERT_TRUE(duo.until([&]() { return app.net()->phase() == net::NetGame::Phase::Room && host.net.can_start() && app.net()->room().map_name == kCommunity; }, 8000));
        ASSERT_TRUE(start(host, kCommunity));
        ASSERT_TRUE(duo.until([&]() { return app.state() == AppState::Playing && host.net.phase() == net::NetGame::Phase::Playing; }, 10000));
        ASSERT_EQ(host.cancels, 0);
        // Downloaded into map_cache_dir, NOT into Original-Ants/Maps (guest folder)!
        ASSERT_TRUE(fs::exists(cache_dir / kCommunity));
        ASSERT_FALSE(fs::exists(dirs.guest() / kCommunity));
        for (int i = 0; i < 400 && app.sim().current_tick() != host.sim.current_tick(); ++i) duo.step(10);
        ASSERT_EQ(app.sim().current_tick(), host.sim.current_tick());
        ASSERT_TRUE(app.sim().state_hash() == host.sim.state_hash());
        app.shutdown();
        srv.shutdown();
    } TEST_END();

    std::cout << "\nplayers' maps application tests: " << g_test_count << " cases, " << g_assert_count << " assertions, " << g_test_failures << " failed\n";
    return g_test_failures == 0 ? 0 : 1;
}
