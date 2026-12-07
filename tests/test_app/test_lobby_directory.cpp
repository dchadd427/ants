// Unit & live-loopback tests for shared HTTP/HTTPS client helpers, JSON parser/serializer,
// and LobbyDirectory slot-pool layout & background polling (GET /lobbies + GET /live).

#include "ants_app/http_client.hpp"
#include "ants_app/lobby_directory.hpp"
#include "ants_net/protocol.hpp"
#include "ants_net/tcp.hpp"
#include "../common/test_assert.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace ants;
using namespace ants::app;

namespace {

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

void run_test_case(const std::string& name, const std::function<void()>& fn) {
    if (const char* filter = std::getenv("ANTS_TEST_FILTER")) {
        if (name.find(filter) == std::string::npos) return;
    }
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(90) << name.substr(0, 90) << " ... " << std::flush;
    const int prev = g_test_failures;
    fn();
    if (g_test_failures == prev) std::cout << "PASS\n";
}

// Tiny loopback HTTP server serving /lobbies and /live for live poller tests.
class MockDirectoryServer {
public:
    MockDirectoryServer(std::string lobbies_json, std::string live_json)
        : lobbies_json_(std::move(lobbies_json)),
          live_json_(std::move(live_json)),
          listener_(net::TcpListener::listen(0, true)) {
        if (listener_) {
            worker_ = std::thread([this]() { serve_loop(); });
        }
    }

    ~MockDirectoryServer() {
        stop_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
    }

    uint16_t port() const noexcept { return listener_ ? listener_->port() : uint16_t{0}; }
    int hits() const noexcept { return hits_.load(std::memory_order_acquire); }
    int lobbies_hits() const noexcept { return lobbies_hits_.load(std::memory_order_acquire); }
    int live_hits() const noexcept { return live_hits_.load(std::memory_order_acquire); }
    void set_drop_lobbies_transport(bool v) noexcept { drop_lobbies_transport_.store(v, std::memory_order_release); }

private:
    void serve_loop() {
        while (!stop_.load(std::memory_order_acquire)) {
            auto stream = listener_->accept_stream();
            if (!stream) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            handle_one(*stream);
        }
    }

    void handle_one(net::TcpStream& s) {
        std::string req;
        uint8_t buf[2048];
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (!stop_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
            const long n = s.recv(buf, sizeof(buf));
            if (n > 0) {
                req.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
                if (req.find("\r\n\r\n") != std::string::npos) break;
            } else if (n < 0) {
                return;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        hits_.fetch_add(1, std::memory_order_acq_rel);
        std::string body;
        std::string status = "200 OK";
        if (req.find("GET /lobbies ") != std::string::npos) {
            lobbies_hits_.fetch_add(1, std::memory_order_acq_rel);
            if (drop_lobbies_transport_.load(std::memory_order_acquire)) {
                s.close();
                return;
            }
            body = lobbies_json_;
        } else if (req.find("GET /live ") != std::string::npos) {
            live_hits_.fetch_add(1, std::memory_order_acq_rel);
            body = live_json_;
        } else {
            status = "404 Not Found";
            body = "{\"error\":\"not_found\"}";
        }
        const std::string resp =
            "HTTP/1.1 " + status + "\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: " + std::to_string(body.size()) + "\r\n"
            "Connection: close\r\n\r\n" + body;
        size_t sent = 0u;
        while (sent < resp.size() && !stop_.load(std::memory_order_acquire)) {
            const long n = s.send(reinterpret_cast<const uint8_t*>(resp.data() + sent), resp.size() - sent);
            if (n < 0) break;
            if (n > 0) sent += static_cast<size_t>(n);
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        s.close();
    }

    std::string lobbies_json_;
    std::string live_json_;
    std::unique_ptr<net::TcpListener> listener_;
    std::atomic<bool> stop_{false};
    std::atomic<int> hits_{0};
    std::atomic<int> lobbies_hits_{0};
    std::atomic<int> live_hits_{0};
    std::atomic<bool> drop_lobbies_transport_{false};
    std::thread worker_;
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== Lobby Directory & Shared HTTP Client ===\n";

    TEST_CASE("LD1 HttpBaseUrl origin policy, ws->http derivation, and AppJson round-trip") {
        HttpBaseUrl base;
        std::string why;
        ASSERT_TRUE(parse_http_base_url("https://beta.playants.org", base, why));
        ASSERT_TRUE(base.tls && base.host == "beta.playants.org" && base.port == 443);
        ASSERT_TRUE(is_http_origin_allowed(base));
        ASSERT_EQ(format_http_base_url(base), std::string("https://beta.playants.org"));
        ASSERT_TRUE(url_matches_origin("https://beta.playants.org/hub/login?desktop=abc123", base));
        ASSERT_FALSE(url_matches_origin("http://beta.playants.org/hub/login?desktop=abc123", base));
        ASSERT_FALSE(url_matches_origin("https://evil.playants.org/hub/login?desktop=abc123", base));
        ASSERT_FALSE(url_matches_origin("https://beta.playants.org:8443/hub/login?desktop=abc123", base));

        HttpBaseUrl remote_http;
        ASSERT_TRUE(parse_http_base_url("http://beta.playants.org", remote_http, why));
        ASSERT_FALSE(is_http_origin_allowed(remote_http));

        HttpBaseUrl local_http;
        ASSERT_TRUE(parse_http_base_url("http://127.0.0.1:8080", local_http, why));
        ASSERT_TRUE(is_http_origin_allowed(local_http));
        ASSERT_TRUE(url_matches_origin("http://127.0.0.1:8080/hub/login?desktop=xyz", local_http));
        ASSERT_FALSE(url_matches_origin("http://127.0.0.1:8088/hub/login?desktop=xyz", local_http));

        ASSERT_EQ(derive_map_server_url("wss://beta.playants.org/ws"), std::string("https://beta.playants.org"));
        ASSERT_EQ(derive_map_server_url("ws://127.0.0.1:8080/ws"), std::string("http://127.0.0.1:8080"));
        ASSERT_EQ(derive_map_server_url("ws://example.org/ws"), std::string());

        AppJson obj = AppJson::make_object();
        obj.set("text", AppJson::make_string("Hi \"Ants\"\n\t\xC3\xA9"));
        obj.set("count", AppJson::make_int(42));
        obj.set("pub", AppJson::make_bool(true));
        const std::string encoded = to_app_json(obj);
        AppJson decoded;
        std::string jerr;
        ASSERT_TRUE(parse_app_json(encoded, decoded, &jerr));
        ASSERT_EQ(decoded.get("text").as_string_or(""), std::string("Hi \"Ants\"\n\t\xC3\xA9"));
        ASSERT_EQ(decoded.get("count").as_int_or(0), int64_t{42});
        ASSERT_TRUE(decoded.get("pub").as_bool_or(false));
    } TEST_END();

    TEST_CASE("LD2 parse_room_slot, room_code_for_slot, and compute_lobby_pool match lobby_pool.js") {
        ASSERT_EQ(parse_room_slot("room-1"), 1);
        ASSERT_EQ(parse_room_slot("ROOM-42"), 42);
        ASSERT_EQ(parse_room_slot("bot-7"), 7);
        ASSERT_EQ(parse_room_slot("p5-k7m2xq"), 5);
        ASSERT_EQ(parse_room_slot(" p12-abc_9 "), 12);
        ASSERT_EQ(parse_room_slot("room-0"), 0);
        ASSERT_EQ(parse_room_slot("p0-abcdef"), 0);
        ASSERT_EQ(parse_room_slot("k7m2xq"), 0);
        ASSERT_EQ(parse_room_slot(""), 0);
        ASSERT_EQ(parse_room_slot("p5-bad!"), 0);

        ASSERT_EQ(room_code_for_slot(4, false), std::string("room-4"));
        uint32_t seq = 0u;
        const std::string priv = room_code_for_slot(3, true, [&seq]() { return seq++; });
        ASSERT_EQ(priv, std::string("p3-abcdef"));
        ASSERT_TRUE(net::public_room_code(priv));
        ASSERT_EQ(parse_room_slot(priv), 3);

        ASSERT_EQ(compute_lobby_pool(0).total_slots, 50);
        ASSERT_EQ(compute_lobby_pool(49).total_slots, 50);
        ASSERT_EQ(compute_lobby_pool(50).total_slots, 60);
        ASSERT_EQ(compute_lobby_pool(59).total_slots, 60);
        ASSERT_EQ(compute_lobby_pool(60).total_slots, 70);
        ASSERT_EQ(compute_lobby_pool(60).empty_slots, 10);
    } TEST_END();

    TEST_CASE("LD3 parse_lobbies_json, parse_live_json, and two-pass compute_slot_layout") {
        const std::string lobbies_json =
            "{\"format\":1,\"count\":2,\"lobbies\":["
            "{\"code\":\"room-5\",\"host\":\"Alice\",\"map\":\"TREASURE.LVL\",\"mode\":\"highest-score\",\"fog\":false,\"people\":2,\"bots\":1,\"free\":1,\"size\":4,\"age\":15,\"slot\":5},"
            "{\"private\":true,\"host\":\"Bob\",\"map\":\"SMALL.LVL\",\"mode\":\"187\",\"fog\":true,\"people\":1,\"bots\":0,\"free\":3,\"size\":4,\"age\":5,\"slot\":2},"
            "{\"code\":\"custom9\",\"host\":\"Cat\",\"map\":\"TINY.LVL\",\"mode\":\"highest-score\",\"fog\":false,\"people\":1,\"bots\":0,\"free\":3,\"size\":4,\"age\":3}"
            "]}";
        const std::string live_json =
            "{\"count\":1,\"sim_rules\":14,\"live\":["
            "{\"id\":\"m1\",\"map\":\"ISLANDS.LVL\",\"mode\":\"187\",\"started\":1700000000,\"turns\":400,\"seconds\":20,\"slot\":3,\"players\":[\"Dan\",\"Eve\"],\"scores\":[12,8],\"sides\":[0,1]}"
            "]}";

        std::vector<LobbyEntry> lobbies;
        std::vector<LiveMatchEntry> live;
        std::string err;
        ASSERT_TRUE(parse_lobbies_json(lobbies_json, lobbies, &err));
        ASSERT_TRUE(parse_live_json(live_json, live, &err));
        ASSERT_EQ(lobbies.size(), size_t{3});
        ASSERT_EQ(live.size(), size_t{1});
        ASSERT_TRUE(lobbies[1].is_private && lobbies[1].code.empty());
        ASSERT_EQ(live[0].players.size(), size_t{2});

        const LobbySlotLayout layout = compute_slot_layout(lobbies, live);
        ASSERT_EQ(layout.total_slots, 50);
        ASSERT_EQ(layout.taken_count, 4);
        ASSERT_EQ(layout.empty_slots, 46);
        ASSERT_EQ(layout.open_public_count, 2);
        // Slots claimed: #5 (Alice), #2 (Bob private), #3 (Live match), then unnumbered Cat gets #1 -> first free is #4!
        ASSERT_EQ(layout.lobbies[0].slot, 1);
        ASSERT_EQ(layout.lobbies[0].host, std::string("Cat"));
        ASSERT_EQ(layout.lobbies[1].slot, 2);
        ASSERT_TRUE(layout.lobbies[1].is_private);
        ASSERT_EQ(layout.lobbies[2].slot, 5);
        ASSERT_EQ(layout.lobbies[2].code, std::string("room-5"));
        ASSERT_EQ(layout.live[0].slot, 3);
        ASSERT_EQ(layout.first_available_slot, 4);

        // High explicit slot expands total_slots cleanly in steps of 10.
        LobbyEntry high;
        high.code = "room-55";
        high.slot = 55;
        const LobbySlotLayout expanded = compute_slot_layout({high}, {});
        ASSERT_EQ(expanded.total_slots, 60);
        ASSERT_EQ(expanded.first_available_slot, 1);

        // Hostile oversized slot values in JSON or codes are clamped/ignored (zero OOM or signed overflow).
        std::vector<LobbyEntry> hostile_lobbies;
        std::vector<LiveMatchEntry> hostile_live;
        ASSERT_TRUE(parse_lobbies_json(
            "{\"lobbies\":[{\"code\":\"room-999999\",\"host\":\"Attacker\",\"map\":\"TINY.LVL\",\"slot\":2147483647},"
            "{\"code\":\"room-1\",\"host\":\"Ok\",\"map\":\"TINY.LVL\",\"slot\":1000000000}]}",
            hostile_lobbies, &err));
        ASSERT_TRUE(parse_live_json(
            "{\"live\":[{\"id\":\"m9\",\"map\":\"TINY.LVL\",\"slot\":2147483647,\"seconds\":999999999}]}",
            hostile_live, &err));
        const LobbySlotLayout safe_layout = compute_slot_layout(hostile_lobbies, hostile_live);
        ASSERT_TRUE(safe_layout.total_slots <= 4096);
        ASSERT_EQ(safe_layout.total_slots, 50);
    } TEST_END();

    TEST_CASE("LD4 LobbyDirectory refuses remote http:// and polls live loopback /lobbies + /live") {
        LobbyDirectory dir;
        ASSERT_FALSE(dir.start("http://beta.playants.org"));
        ASSERT_FALSE(dir.running());

        MockDirectoryServer srv(
            "{\"format\":1,\"count\":1,\"lobbies\":["
            "{\"code\":\"room-1\",\"host\":\"DChadd\",\"map\":\"TREASURE.LVL\",\"mode\":\"highest-score\",\"fog\":false,\"people\":1,\"bots\":2,\"free\":1,\"size\":4,\"age\":8,\"slot\":1},"
            "{\"private\":true,\"host\":\"Friend\",\"map\":\"TINY.LVL\",\"mode\":\"highest-score\",\"fog\":false,\"people\":1,\"bots\":0,\"free\":3,\"size\":4,\"age\":4,\"slot\":2}"
            "]}",
            "{\"count\":1,\"live\":["
            "{\"id\":\"live-9\",\"map\":\"SMALL.LVL\",\"mode\":\"187\",\"started\":1700000100,\"turns\":120,\"seconds\":6,\"slot\":3,\"players\":[\"Alice\",\"Bob\"],\"scores\":[5,4],\"sides\":[0,1]}"
            "]}");
        ASSERT_TRUE(srv.port() != 0u);
        ASSERT_TRUE(dir.start("http://127.0.0.1:" + std::to_string(srv.port()), 5000));
        ASSERT_TRUE(dir.running());

        LobbyDirectorySnapshot snap;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
        while (std::chrono::steady_clock::now() < deadline) {
            snap = dir.snapshot();
            if (snap.loaded && snap.ok) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        ASSERT_TRUE(snap.loaded && snap.ok);
        ASSERT_EQ(snap.layout.lobbies.size(), size_t{2});
        ASSERT_EQ(snap.layout.live.size(), size_t{1});
        ASSERT_EQ(dir.open_public_count(), 1);
        ASSERT_EQ(dir.first_available_slot(), 4);

        const uint64_t gen_before = snap.generation;
        dir.refresh_now();
        const auto refresh_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
        while (std::chrono::steady_clock::now() < refresh_deadline) {
            if (dir.snapshot().generation > gen_before) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        ASSERT_TRUE(dir.snapshot().generation > gen_before);
        dir.stop();
        ASSERT_FALSE(dir.running());
    } TEST_END();

    TEST_CASE("LD5 LobbyDirectory offline backoff, /live transport short-circuit, refresh_now reset, and recovery") {
        // Pure backoff ladder: 4s -> 8s -> 15s -> 30s -> 60s + +/-25% jitter, clamped [1s, 60s].
        ASSERT_EQ(lobby_directory_backoff_ms(1u, 0.5), uint64_t{4000u});
        ASSERT_EQ(lobby_directory_backoff_ms(2u, 0.5), uint64_t{8000u});
        ASSERT_EQ(lobby_directory_backoff_ms(3u, 0.5), uint64_t{15000u});
        ASSERT_EQ(lobby_directory_backoff_ms(4u, 0.5), uint64_t{30000u});
        ASSERT_EQ(lobby_directory_backoff_ms(5u, 0.5), uint64_t{60000u});
        ASSERT_EQ(lobby_directory_backoff_ms(50u, 0.5), uint64_t{60000u});
        ASSERT_EQ(lobby_directory_backoff_ms(1u, 0.0), uint64_t{3000u});
        ASSERT_EQ(lobby_directory_backoff_ms(1u, 1.0), uint64_t{5000u});
        ASSERT_EQ(lobby_directory_backoff_ms(5u, 1.0), uint64_t{60000u});

        MockDirectoryServer srv(
            "{\"format\":1,\"count\":0,\"lobbies\":[]}",
            "{\"count\":0,\"live\":[]}");
        srv.set_drop_lobbies_transport(true);
        ASSERT_TRUE(srv.port() != 0u);

        LobbyDirectory dir;
        dir.set_backoff_override_base_ms_for_test(120u);
        ASSERT_TRUE(dir.start("http://127.0.0.1:" + std::to_string(srv.port()), 5000));

        const auto wait_for = [](const std::function<bool()>& pred, int ms) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end) {
                if (pred()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            return pred();
        };

        // Wait for 2 consecutive offline transport failures; GET /live MUST be short-circuited (0 hits)!
        ASSERT_TRUE(wait_for([&]() {
            const auto s = dir.snapshot();
            return s.loaded && !s.ok && s.consecutive_failures >= 2u;
        }, 4000));
        ASSERT_EQ(srv.live_hits(), 0);
        ASSERT_TRUE(srv.lobbies_hits() >= 2);
        ASSERT_FALSE(dir.snapshot().recovered_from_offline);

        // Server returns; refresh_now() wakes immediately, resets backoff, sets recovered_from_offline, and polls /live.
        srv.set_drop_lobbies_transport(false);
        dir.refresh_now();
        ASSERT_TRUE(wait_for([&]() {
            const auto s = dir.snapshot();
            return s.ok && s.consecutive_failures == 0u;
        }, 2500));
        ASSERT_TRUE(dir.snapshot().recovered_from_offline);
        ASSERT_TRUE(srv.live_hits() >= 1);

        dir.stop();
        ASSERT_FALSE(dir.running());
    } TEST_END();

    std::cout << "\nlobby directory: " << g_test_count << " tests, " << g_assert_count << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
