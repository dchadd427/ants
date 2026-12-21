// Unit & live-loopback tests for native HubClient: OS-protected token storage (DPAPI / 0600),
// RFC 6455 Text-frame parser, prod+dev Hub JSON protocol parsing, error mapping, and full
// loopback Discord desktop handoff + authenticated /hub/ws chat & presence + logout.

#include "ants_app/hub_client.hpp"
#include "ants_app/hub_chat_panel_3d.hpp"
#include "ants_net/protocol.hpp"
#include "ants_net/tcp.hpp"
#include "ants_net/ws.hpp"
#include "../common/test_assert.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace ants;
using namespace ants::app;
namespace fs = std::filesystem;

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

std::string make_temp_token_path() {
    std::random_device rd;
    const uint32_t r = rd();
    const fs::path dir = fs::temp_directory_path() / ("ants_hub_test_" + std::to_string(r));
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / "hub_session.dat").string();
}

// Lightweight loopback mock Hub server implementing /hub/desktop/{start,poll,me,logout} + /hub/ws.
class MockHubServer {
public:
    static constexpr const char* kSessionToken = "0123456789abcdef0123456789abcdef";
    static constexpr const char* kPlayPass = "1700000000.fedcba9876543210fedcba9876543210";

    MockHubServer() : listener_(net::TcpListener::listen(0, true)) {
        if (listener_) worker_ = std::thread([this]() { accept_loop(); });
    }

    ~MockHubServer() {
        stop_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
        for (auto& t : client_threads_) {
            if (t.joinable()) t.join();
        }
    }

    uint16_t port() const noexcept { return listener_ ? listener_->port() : uint16_t{0}; }
    bool saw_origin_or_cookie() const noexcept { return saw_origin_or_cookie_.load(std::memory_order_acquire); }
    int logout_count() const noexcept { return logout_count_.load(std::memory_order_acquire); }
    int logout_nonempty_count() const noexcept { return logout_nonempty_count_.load(std::memory_order_acquire); }
    int authed_ws_count() const noexcept { return authed_ws_count_.load(std::memory_order_acquire); }
    int ws_accept_count() const noexcept { return ws_accept_count_.load(std::memory_order_acquire); }
    int me_count() const noexcept { return me_count_.load(std::memory_order_acquire); }
    void set_poll_force_status(int status) noexcept { poll_force_status_.store(status, std::memory_order_release); }
    void set_start_expires_in(int sec) noexcept { start_expires_in_.store(sec, std::memory_order_release); }
    void set_ws_reject_upgrade(bool v) noexcept { ws_reject_upgrade_.store(v, std::memory_order_release); }
    void set_ws_close_immediately(bool v) noexcept { ws_close_immediately_.store(v, std::memory_order_release); }
    void set_ws_ignore_pings(bool v) noexcept { ws_ignore_pings_.store(v, std::memory_order_release); }
    void set_me_fail_once(bool v) noexcept { me_fail_once_.store(v, std::memory_order_release); }
    std::string last_here_frame() const {
        std::lock_guard<std::mutex> lk(mu_);
        return last_here_frame_;
    }
    int unauth_room_colors_count() const noexcept { return unauth_room_colors_count_.load(std::memory_order_acquire); }
    int room_colors_sync_count() const noexcept { return room_colors_sync_count_.load(std::memory_order_acquire); }
    std::string last_room_colors_room() const {
        std::lock_guard<std::mutex> lk(mu_);
        return last_room_colors_room_;
    }

private:
    void accept_loop() {
        while (!stop_.load(std::memory_order_acquire)) {
            auto stream = listener_->accept_stream();
            if (!stream) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            client_threads_.emplace_back([this, s = std::move(stream)]() mutable { handle_conn(std::move(s)); });
        }
    }

    static bool send_all(net::TcpStream& s, const uint8_t* data, size_t len, const std::atomic<bool>& stop) {
        size_t sent = 0u;
        while (sent < len && !stop.load(std::memory_order_acquire)) {
            const long n = s.send(data + sent, len - sent);
            if (n < 0) return false;
            if (n > 0) sent += static_cast<size_t>(n);
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return sent == len;
    }

    static bool send_ws_text(net::TcpStream& s, const std::string& text, const std::atomic<bool>& stop) {
        const auto frame = net::ws_encode_frame(net::WsOpcode::Text, reinterpret_cast<const uint8_t*>(text.data()), text.size());
        return send_all(s, frame.data(), frame.size(), stop);
    }

    void handle_conn(std::unique_ptr<net::TcpStream> s) {
        std::string req;
        uint8_t buf[4096];
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        size_t hdr_end = std::string::npos;
        while (!stop_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
            const long n = s->recv(buf, sizeof(buf));
            if (n > 0) {
                req.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
                hdr_end = req.find("\r\n\r\n");
                if (hdr_end != std::string::npos) break;
            } else if (n < 0) {
                return;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        if (hdr_end == std::string::npos) return;
        const std::string headers = req.substr(0u, hdr_end);
        std::string lower = headers;
        for (char& c : lower) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (lower.find("\r\norigin:") != std::string::npos || lower.find("\r\ncookie:") != std::string::npos) {
            saw_origin_or_cookie_.store(true, std::memory_order_release);
        }
        const bool has_bearer = headers.find(std::string("Authorization: Bearer ") + kSessionToken) != std::string::npos;

        if (headers.find("GET /hub/ws ") != std::string::npos) {
            if (ws_reject_upgrade_.load(std::memory_order_acquire)) {
                const std::string rej = "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                send_all(*s, reinterpret_cast<const uint8_t*>(rej.data()), rej.size(), stop_);
                s->close();
                return;
            }
            const size_t kpos = headers.find("Sec-WebSocket-Key: ");
            if (kpos == std::string::npos) return;
            const size_t kend = headers.find("\r\n", kpos);
            const std::string key = headers.substr(kpos + 19u, kend - (kpos + 19u));
            const std::string accept = net::ws_accept_key(key);
            const std::string upgrade =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
            if (!send_all(*s, reinterpret_cast<const uint8_t*>(upgrade.data()), upgrade.size(), stop_)) return;
            ws_accept_count_.fetch_add(1, std::memory_order_acq_rel);
            if (has_bearer) authed_ws_count_.fetch_add(1, std::memory_order_acq_rel);

            if (ws_close_immediately_.load(std::memory_order_acquire)) {
                s->close();
                return;
            }

            const std::string welcome = has_bearer
                ? "{\"t\":\"welcome\",\"you\":{\"name\":\"DChadd\",\"mod\":true},\"online\":3,\"history\":[{\"who\":\"Alice\",\"text\":\"Welcome!\",\"ts\":1700000000}]}"
                : "{\"t\":\"welcome\",\"you\":null,\"online\":2,\"history\":[{\"who\":\"Alice\",\"text\":\"Welcome!\",\"ts\":1700000000}]}";
            send_ws_text(*s, welcome, stop_);

            // Pump masked client text frames until close or stop.
            std::vector<uint8_t> in;
            while (!stop_.load(std::memory_order_acquire)) {
                const long n = s->recv(buf, sizeof(buf));
                if (n > 0) {
                    in.insert(in.end(), buf, buf + n);
                    while (in.size() >= 6u) {
                        const uint8_t op = static_cast<uint8_t>(in[0] & 0x0Fu);
                        const bool masked = (in[1] & 0x80u) != 0u;
                        size_t plen = static_cast<size_t>(in[1] & 0x7Fu);
                        size_t pos = 2u;
                        if (plen == 126u) {
                            if (in.size() < 4u) break;
                            plen = (static_cast<size_t>(in[2]) << 8u) | static_cast<size_t>(in[3]);
                            pos = 4u;
                        }
                        if (!masked || in.size() < pos + 4u + plen) break;
                        std::string payload(plen, '\0');
                        for (size_t i = 0u; i < plen; ++i) {
                            payload[i] = static_cast<char>(in[pos + 4u + i] ^ in[pos + (i & 3u)]);
                        }
                        in.erase(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(pos + 4u + plen));
                        if (op == 0x8u) return;
                        if (op == 0x9u) {
                            if (!ws_ignore_pings_.load(std::memory_order_acquire)) {
                                const auto pong = net::ws_encode_frame(net::WsOpcode::Pong, reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
                                send_all(*s, pong.data(), pong.size(), stop_);
                            }
                        } else if (op == 0x1u) {
                            AppJson msg;
                            if (parse_app_json(payload, msg) && msg.is_object()) {
                                const std::string t = msg.get("t").as_string_or("");
                                if (t == "say") {
                                    if (!has_bearer) {
                                        send_ws_text(*s, "{\"t\":\"err\",\"code\":\"login\"}", stop_);
                                    } else {
                                        AppJson echo = AppJson::make_object();
                                        echo.set("t", AppJson::make_string("line"));
                                        echo.set("who", AppJson::make_string("DChadd"));
                                        echo.set("text", AppJson::make_string(msg.get("text").as_string_or("")));
                                        echo.set("ts", AppJson::make_int(1700000100));
                                        echo.set("mod", AppJson::make_bool(true));
                                        send_ws_text(*s, to_app_json(echo), stop_);
                                    }
                                } else if (t == "here") {
                                    std::lock_guard<std::mutex> lk(mu_);
                                    last_here_frame_ = payload;
                                } else if (t == "room_colors_sync") {
                                    room_colors_sync_count_.fetch_add(1, std::memory_order_acq_rel);
                                    const std::string room = msg.get("room").as_string_or("");
                                    std::string saved_json;
                                    {
                                        std::lock_guard<std::mutex> lk(mu_);
                                        last_room_colors_room_ = room;
                                        if (!room.empty() && room == stored_color_room_) {
                                            saved_json = stored_room_colors_json_;
                                        }
                                    }
                                    if (!room.empty()) {
                                        if (saved_json.empty()) {
                                            saved_json = "{\"t\":\"room_colors\",\"room\":\"" + room + "\",\"colors\":[\"\",\"\",\"\",\"\"]}";
                                        }
                                        send_ws_text(*s, saved_json, stop_);
                                    }
                                } else if (t == "room_colors") {
                                    if (!has_bearer) {
                                        unauth_room_colors_count_.fetch_add(1, std::memory_order_acq_rel);
                                        send_ws_text(*s, "{\"t\":\"err\",\"code\":\"login\"}", stop_);
                                    } else {
                                        const std::string room = msg.get("room").as_string_or("");
                                        {
                                            std::lock_guard<std::mutex> lk(mu_);
                                            stored_color_room_ = room;
                                            stored_room_colors_json_ = payload;
                                            last_room_colors_room_ = room;
                                        }
                                        send_ws_text(*s, payload, stop_);
                                    }
                                }
                            }
                        }
                    }
                } else if (n < 0) {
                    return;
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            }
            return;
        }

        std::string status = "200 OK";
        std::string body = "{}";
        if (headers.find("POST /hub/desktop/start ") != std::string::npos) {
            body = "{\"login_url\":\"http://127.0.0.1:" + std::to_string(port()) + "/hub/login?desktop=code123\",\"poll_token\":\"poll_secret_1\",\"user_code\":\"ABCD-2345\",\"expires_in\":" + std::to_string(start_expires_in_.load(std::memory_order_acquire)) + "}";
        } else if (headers.find("POST /hub/desktop/poll ") != std::string::npos) {
            const int forced = poll_force_status_.load(std::memory_order_acquire);
            if (forced == 403) {
                status = "403 Forbidden";
                body = "{\"error\":\"address\"}";
            } else if (forced == 500) {
                status = "500 Internal Server Error";
                body = "{\"error\":\"busy\"}";
            } else {
                const int n = poll_count_.fetch_add(1, std::memory_order_acq_rel);
                if (n == 0) {
                    body = "{\"done\":false}";
                } else {
                    body = std::string("{\"done\":true,\"token\":\"") + kSessionToken +
                           "\",\"you\":{\"name\":\"DChadd\",\"role\":\"mod\"},\"play\":{\"name\":\"DChadd\",\"pass\":\"" + kPlayPass + "\"}}";
                }
            }
        } else if (headers.find("GET /hub/desktop/me ") != std::string::npos) {
            me_count_.fetch_add(1, std::memory_order_acq_rel);
            if (me_fail_once_.exchange(false, std::memory_order_acq_rel)) {
                status = "503 Service Unavailable";
                body = "{\"error\":\"busy\"}";
            } else if (!has_bearer) {
                status = "401 Unauthorized";
                body = "{\"error\":\"unauthorized\"}";
            } else {
                body = std::string("{\"you\":{\"name\":\"DChadd\",\"mod\":true},\"play\":{\"name\":\"DChadd\",\"pass\":\"") + kPlayPass + "\"}}";
            }
        } else if (headers.find("POST /hub/desktop/logout ") != std::string::npos) {
            const bool cl_zero = lower.find("\r\ncontent-length: 0\r\n") != std::string::npos ||
                                 lower.rfind("\r\ncontent-length: 0") == lower.size() - 19u;
            const bool has_body = (req.size() > hdr_end + 4u);
            if (!cl_zero || has_body) {
                logout_nonempty_count_.fetch_add(1, std::memory_order_acq_rel);
                status = "400 Bad Request";
                body = "{\"error\":\"body\"}";
            } else {
                if (has_bearer) logout_count_.fetch_add(1, std::memory_order_acq_rel);
                body = "{\"ok\":true}";
            }
        } else {
            status = "404 Not Found";
            body = "{\"error\":\"not_found\"}";
        }
        const std::string resp =
            "HTTP/1.1 " + status + "\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: " + std::to_string(body.size()) + "\r\n"
            "Connection: close\r\n\r\n" + body;
        send_all(*s, reinterpret_cast<const uint8_t*>(resp.data()), resp.size(), stop_);
        s->close();
    }

    std::unique_ptr<net::TcpListener> listener_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> saw_origin_or_cookie_{false};
    std::atomic<int> poll_count_{0};
    std::atomic<int> logout_count_{0};
    std::atomic<int> logout_nonempty_count_{0};
    std::atomic<int> authed_ws_count_{0};
    std::atomic<int> ws_accept_count_{0};
    std::atomic<int> me_count_{0};
    std::atomic<int> poll_force_status_{0};
    std::atomic<int> start_expires_in_{300};
    std::atomic<bool> ws_reject_upgrade_{false};
    std::atomic<bool> ws_close_immediately_{false};
    std::atomic<bool> ws_ignore_pings_{false};
    std::atomic<bool> me_fail_once_{false};
    std::atomic<int> unauth_room_colors_count_{0};
    std::atomic<int> room_colors_sync_count_{0};
    mutable std::mutex mu_;
    std::string last_here_frame_;
    std::string last_room_colors_room_;
    std::string stored_color_room_;
    std::string stored_room_colors_json_;
    std::thread worker_;
    std::vector<std::thread> client_threads_;
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== Native Hub & Discord Auth Client ===\n";

    TEST_CASE("HC1 Token validation, error code mapping, and OS-protected token storage") {
        const std::string good = "0123456789abcdef0123456789abcdef";
        ASSERT_TRUE(is_valid_hub_session_token(good));
        ASSERT_FALSE(is_valid_hub_session_token("0123456789ABCDEF0123456789abcdef"));  // uppercase rejected
        ASSERT_FALSE(is_valid_hub_session_token("0123456789abcdef"));                   // too short
        ASSERT_FALSE(is_valid_hub_session_token(good + "0"));                           // too long
        ASSERT_FALSE(is_valid_hub_session_token("0123456789abcdeg0123456789abcdef"));  // non-hex

        for (const char* code : {"rate", "quota", "muted", "banned", "young", "long", "login", "here"}) {
            ASSERT_FALSE(map_hub_error_code(code).empty());
        }
        ASSERT_TRUE(map_hub_error_code("login").find("Discord") != std::string::npos);

        const std::string path = make_temp_token_path();
        std::string err;
        ASSERT_FALSE(hub_token_store_save(path, "invalid-token", &err));
        ASSERT_TRUE(hub_token_store_save(path, good, &err));
#if defined(_WIN32)
        // Verify Windows DPAPI ciphertext on disk does NOT contain the raw plaintext token.
        {
            std::ifstream in(path, std::ios::binary);
            std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            ASSERT_FALSE(raw.empty());
            ASSERT_TRUE(raw.find(good) == std::string::npos);
        }
#endif
        std::string loaded;
        ASSERT_TRUE(hub_token_store_load(path, loaded, &err));
        ASSERT_EQ(loaded, good);
        ASSERT_TRUE(hub_token_store_clear(path));
        ASSERT_FALSE(hub_token_store_load(path, loaded, &err));
        std::error_code ec;
        fs::remove_all(fs::path(path).parent_path(), ec);
    } TEST_END();

    TEST_CASE("HC2 Dual prod+dev Hub WS JSON parsing, me JSON parsing, and outgoing encoders") {
        HubSnapshot st;
        ASSERT_TRUE(hub_parse_ws_message(
            "{\"t\":\"welcome\",\"you\":{\"name\":\"DChadd\",\"mod\":true},\"online\":7,"
            "\"history\":[{\"who\":\"Alice\",\"text\":\"gg\",\"ts\":1700000000,\"platform\":\"web\"}]}",
            st, 1000u));
        ASSERT_TRUE(st.account.signed_in && st.account.name == "DChadd" && st.account.is_mod);
        ASSERT_EQ(st.history_generation, st.chat_generation);
        ASSERT_EQ(st.online_count, 7);
        ASSERT_EQ(st.lines.size(), size_t{1});
        ASSERT_EQ(st.lines[0].who, std::string("Alice"));
        ASSERT_EQ(st.lines[0].ts_ms, int64_t{1700000000000LL});

        // Dev-style message fields (`name`, `count`, `t:"players"`).
        ASSERT_TRUE(hub_parse_ws_message("{\"t\":\"line\",\"name\":\"Bob\",\"text\":\"ready\",\"at\":1700000005000,\"client\":\"desktop\"}", st, 1500u));
        ASSERT_EQ(st.chat_generation - st.history_generation, 1u);
        ASSERT_EQ(st.lines.size(), size_t{2});
        ASSERT_EQ(st.lines[1].who, std::string("Bob"));
        ASSERT_EQ(st.lines[1].platform, std::string("desktop"));

        ASSERT_TRUE(hub_parse_ws_message("{\"t\":\"online\",\"count\":11}", st, 1600u));
        ASSERT_EQ(st.online_count, 11);
        ASSERT_TRUE(hub_parse_ws_message("{\"t\":\"online\",\"n\":14}", st, 1700u));
        ASSERT_EQ(st.online_count, 14);

        ASSERT_TRUE(hub_parse_ws_message(
            "{\"t\":\"who\",\"players\":[{\"who\":\"DChadd\",\"at\":\"wait\",\"map\":\"TREASURE.LVL\",\"slot\":1,\"pub\":true,\"mod\":true}]}",
            st, 1800u));
        ASSERT_EQ(st.players.size(), size_t{1});
        ASSERT_EQ(st.players[0].name, std::string("DChadd"));
        ASSERT_EQ(st.players[0].at, std::string("wait"));
        ASSERT_TRUE(st.players[0].is_public && st.players[0].is_mod);

        ASSERT_TRUE(hub_parse_ws_message("{\"t\":\"err\",\"code\":\"rate\",\"retry_after_ms\":3500}", st, 2000u));
        ASSERT_EQ(st.last_error_code, std::string("rate"));
        HubSnapshot suspended{};
        ASSERT_TRUE(hub_parse_ws_message(R"({"t":"bye","why":"banned"})", suspended, 2000u));
        ASSERT_EQ(suspended.last_error, std::string("Your access to Ants & Uncles has been suspended."));
        ASSERT_EQ(map_hub_error_code("banned", "private"), suspended.last_error);
        ASSERT_EQ(st.rate_limit_until_ms, uint64_t{5500u});

        HubAccount acc;
        HubPlayPass pass;
        ASSERT_TRUE(hub_parse_me_json(
            "{\"you\":{\"name\":\"DChadd\",\"role\":\"mod\"},\"play\":{\"name\":\"DChadd\",\"pass\":\"1700000000.0123456789abcdef0123456789abcdef\"}}",
            acc, pass));
        ASSERT_TRUE(acc.signed_in && acc.is_mod && pass.valid());
        ASSERT_EQ(pass.name, std::string("DChadd"));

        ASSERT_EQ(hub_encode_say_json("hello"), std::string("{\"t\":\"say\",\"text\":\"hello\"}"));
        const std::string here = hub_encode_here_json(HubPresence{"invalid", "TINY.LVL", 2, true});
        ASSERT_TRUE(here.find("\"at\":\"look\"") != std::string::npos);
        ASSERT_TRUE(here.find("\"slot\":2") != std::string::npos);
    } TEST_END();

    TEST_CASE("HC3 HubTextFrameParser handles fragmented text, ping/pong, close, and rejects masked/invalid frames") {
        HubTextFrameParser p;
        const std::string part1 = "{\"t\":\"on";
        const std::string part2 = "line\",\"n\":5}";
        const auto f1 = net::ws_encode_frame(net::WsOpcode::Text, reinterpret_cast<const uint8_t*>(part1.data()), part1.size(), false);
        const auto ping = net::ws_encode_frame(net::WsOpcode::Ping, reinterpret_cast<const uint8_t*>("hi"), 2u, true);
        const auto f2 = net::ws_encode_frame(net::WsOpcode::Continuation, reinterpret_cast<const uint8_t*>(part2.data()), part2.size(), true);
        p.feed(f1.data(), f1.size());
        p.feed(ping.data(), ping.size());
        p.feed(f2.data(), f2.size());

        const auto e1 = p.next();
        ASSERT_EQ(e1.type, HubTextFrameParser::EventType::Ping);
        ASSERT_EQ(e1.payload.size(), size_t{2});
        const auto e2 = p.next();
        ASSERT_EQ(e2.type, HubTextFrameParser::EventType::Text);
        ASSERT_EQ(e2.text, std::string("{\"t\":\"online\",\"n\":5}"));
        ASSERT_EQ(p.next().type, HubTextFrameParser::EventType::NeedMore);

        // Masked server frame is a protocol error (1002).
        const std::array<uint8_t, 4> mask = {1, 2, 3, 4};
        const auto bad = net::ws_encode_frame(net::WsOpcode::Text, reinterpret_cast<const uint8_t*>("x"), 1u, true, &mask);
        p.feed(bad.data(), bad.size());
        const auto e3 = p.next();
        ASSERT_EQ(e3.type, HubTextFrameParser::EventType::Error);
        ASSERT_EQ(e3.close_code, uint16_t{1002});
    } TEST_END();

    TEST_CASE("HC4 Live loopback HubClient: guest read-only -> Discord handoff -> DPAPI store -> authed WS chat & presence -> logout") {
        MockHubServer srv;
        ASSERT_TRUE(srv.port() != 0u);
        const std::string token_path = make_temp_token_path();

        HubClient hub;
        ASSERT_FALSE(hub.start("http://play.playants.org"));  // remote plain http refused

        hub.set_token_store_path(token_path);
        std::string opened_url;
        std::mutex url_mu;
        hub.set_url_opener([&](const std::string& url) {
            std::lock_guard<std::mutex> lk(url_mu);
            opened_url = url;
            return true;
        });

        ASSERT_TRUE(hub.start("http://127.0.0.1:" + std::to_string(srv.port())));

        // 1. Wait for guest read-only WS connection and history.
        const auto wait_for = [](const std::function<bool()>& pred, int ms) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end) {
                if (pred()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            return pred();
        };
        ASSERT_TRUE(wait_for([&]() {
            const auto s = hub.snapshot();
            return s.ws_status == HubWsStatus::Connected && s.lines.size() == 1u;
        }, 4000));
        ASSERT_FALSE(hub.signed_in());
        // Guests cannot send Hub chat.
        const auto guest_send = hub.send_chat("guest test");
        ASSERT_FALSE(guest_send.queued);
        ASSERT_TRUE(guest_send.error.find("Discord") != std::string::npos);

        // 2. Start Discord desktop OAuth handoff and verify browser URL + completion + encrypted token persistence.
        ASSERT_TRUE(hub.start_discord_login());
        ASSERT_TRUE(wait_for([&]() {
            return hub.signed_in() && hub.play_pass().valid() && srv.authed_ws_count() >= 1;
        }, 6000));
        {
            std::lock_guard<std::mutex> lk(url_mu);
            ASSERT_TRUE(opened_url.find("/hub/login?desktop=code123") != std::string::npos);
        }
        ASSERT_FALSE(srv.saw_origin_or_cookie());
        std::string stored;
        ASSERT_TRUE(hub_token_store_load(token_path, stored));
        ASSERT_EQ(stored, std::string(MockHubServer::kSessionToken));
        ASSERT_EQ(hub.play_pass().pass, std::string(MockHubServer::kPlayPass));
        ASSERT_EQ(hub.play_pass().origin, std::string("http://127.0.0.1:") + std::to_string(srv.port()));

        // 3. Authenticated send_chat succeeds, arrives back over WS, and duplicate guard blocks immediate repeat.
        const auto send1 = hub.send_chat("hello crossplay!");
        ASSERT_TRUE(send1.queued);
        const auto dup = hub.send_chat("hello crossplay!");
        ASSERT_FALSE(dup.queued);
        ASSERT_TRUE(wait_for([&]() {
            const auto s = hub.snapshot();
            return !s.lines.empty() && s.lines.back().text == "hello crossplay!" && s.lines.back().who == "DChadd";
        }, 4000));

        // 4. Presence broadcast.
        hub.send_presence(HubPresence{"wait", "TREASURE.LVL", 1, true});
        ASSERT_TRUE(wait_for([&]() { return srv.last_here_frame().find("\"at\":\"wait\"") != std::string::npos; }, 3000));

        // 5. Logout revokes server session with Content-Length: 0 empty body, wipes token file, and returns to guest state.
        hub.logout();
        ASSERT_TRUE(wait_for([&]() { return !hub.signed_in() && srv.logout_count() >= 1; }, 4000));
        ASSERT_EQ(srv.logout_nonempty_count(), 0);
        ASSERT_FALSE(hub_token_store_load(token_path, stored));

        hub.stop();
        std::error_code ec;
        fs::remove_all(fs::path(token_path).parent_path(), ec);
    } TEST_END();

    TEST_CASE("HC5 Per-origin Hub token isolation, legacy prod-only migration, and strict external/login URL validation") {
        const std::string prod_tok = "11111111111111111111111111111111";
        const std::string dev_tok = "22222222222222222222222222222222";
        const std::string base_path = make_temp_token_path();

        HttpBaseUrl prod_base;
        HttpBaseUrl dev_base;
        std::string why;
        ASSERT_TRUE(parse_http_base_url("https://play.playants.org", prod_base, why));
        ASSERT_TRUE(parse_http_base_url("http://127.0.0.1:8080", dev_base, why));
        ASSERT_EQ(hub_origin_key(prod_base), std::string("https://play.playants.org"));
        ASSERT_EQ(hub_origin_key(dev_base), std::string("http://127.0.0.1:8080"));
        ASSERT_NE(hub_token_store_path_for_origin(base_path, prod_base), hub_token_store_path_for_origin(base_path, dev_base));

        // 1. Origin-bound v2 record refuses cross-origin loads.
        std::string err;
        std::string loaded;
        ASSERT_TRUE(hub_token_store_save_for_origin(base_path, "https://play.playants.org", prod_tok, &err));
        ASSERT_TRUE(hub_token_store_load_for_origin(base_path, "https://play.playants.org", loaded, &err));
        ASSERT_EQ(loaded, prod_tok);
        ASSERT_FALSE(hub_token_store_load_for_origin(base_path, "https://beta.playants.org", loaded, &err));
        ASSERT_TRUE(loaded.empty());
        ASSERT_FALSE(hub_token_store_load_for_origin(base_path, "http://127.0.0.1:8080", loaded, &err));
        ASSERT_TRUE(loaded.empty());
        ASSERT_FALSE(hub_token_store_load_for_origin(base_path, "https://evil.example.org", loaded, &err));
        ASSERT_TRUE(loaded.empty());

        // 2. Legacy bare 32-hex record is accepted ONLY for https://play.playants.org (never dev/old-beta/third-party origins).
        ASSERT_TRUE(hub_token_store_save(base_path, dev_tok, &err));
        bool was_legacy = false;
        ASSERT_FALSE(hub_token_store_load_for_origin(base_path, "http://127.0.0.1:8080", loaded, &err, &was_legacy));
        ASSERT_FALSE(hub_token_store_load_for_origin(base_path, "https://beta.playants.org", loaded, &err, &was_legacy));
        ASSERT_FALSE(hub_token_store_load_for_origin(base_path, "https://evil.example.org", loaded, &err, &was_legacy));
        ASSERT_TRUE(hub_token_store_load_for_origin(base_path, "https://play.playants.org", loaded, &err, &was_legacy));
        ASSERT_TRUE(was_legacy);
        ASSERT_EQ(loaded, dev_tok);

        // 3. External URL and Hub login URL defense-in-depth checks.
        ASSERT_TRUE(is_safe_external_url("https://play.playants.org/hub/login?desktop=0123456789abcdef", true));
        ASSERT_FALSE(is_safe_external_url("https://beta.playants.org/hub/login?desktop=0123456789abcdef", true));
        ASSERT_TRUE(is_safe_external_url("http://127.0.0.1:8080/hub/login?desktop=abc", false));
        ASSERT_FALSE(is_safe_external_url("http://127.0.0.1:8080/hub/login?desktop=abc", true));
        ASSERT_FALSE(is_safe_external_url("http://play.playants.org/hub/login?desktop=abc", false));
        ASSERT_FALSE(is_safe_external_url("file:///C:/Windows/System32/cmd.exe", false));
        ASSERT_FALSE(is_safe_external_url("ms-msdt:/id", false));
        ASSERT_FALSE(is_safe_external_url("javascript:alert(1)", false));
        ASSERT_FALSE(is_safe_external_url("\\\\server\\share\\file", false));
        ASSERT_FALSE(is_safe_external_url("https://play.playants.org/hub/login?desktop=abc\"&x=1", false));
        ASSERT_FALSE(is_safe_external_url("https://play.playants.org/hub/login?desktop=abc#frag", false));

        ASSERT_TRUE(is_valid_hub_login_url("https://play.playants.org/hub/login?desktop=0123456789abcdef", prod_base, true));
        ASSERT_FALSE(is_valid_hub_login_url("https://play.playants.org/redirect?next=/hub/login?desktop=abc", prod_base, true));
        ASSERT_FALSE(is_valid_hub_login_url("https://play.playants.org/hub/login?desktop=abc&extra=1", prod_base, true));
        ASSERT_FALSE(is_valid_hub_login_url("https://play.playants.org/hub/login?desktop=", prod_base, true));
        ASSERT_FALSE(is_valid_hub_login_url("https://other.example.org/hub/login?desktop=abc", prod_base, false));

        std::error_code ec;
        fs::remove_all(fs::path(base_path).parent_path(), ec);
    } TEST_END();

    TEST_CASE("HC6 Backoff ladder, jitter bounds, do_poll_login 403 fail-fast and expiry timeout") {
        // 1. Polite capped backoff ladder: 2s -> 4s -> 8s -> 15s -> 30s -> 60s + +/-25% jitter, never gives up.
        ASSERT_EQ(hub_ws_backoff_ms(0u, 0.5), uint64_t{2000u});
        ASSERT_EQ(hub_ws_backoff_ms(1u, 0.5), uint64_t{4000u});
        ASSERT_EQ(hub_ws_backoff_ms(2u, 0.5), uint64_t{8000u});
        ASSERT_EQ(hub_ws_backoff_ms(3u, 0.5), uint64_t{15000u});
        ASSERT_EQ(hub_ws_backoff_ms(4u, 0.5), uint64_t{30000u});
        ASSERT_EQ(hub_ws_backoff_ms(5u, 0.5), uint64_t{60000u});
        ASSERT_EQ(hub_ws_backoff_ms(60u, 0.5), uint64_t{60000u});
        ASSERT_EQ(hub_ws_backoff_ms(0u, 0.0), uint64_t{1500u});
        ASSERT_EQ(hub_ws_backoff_ms(0u, 1.0), uint64_t{2500u});
        ASSERT_EQ(hub_ws_backoff_ms(5u, 0.0), uint64_t{45000u});
        ASSERT_EQ(hub_ws_backoff_ms(5u, 1.0), uint64_t{60000u});

        const auto wait_for = [](const std::function<bool()>& pred, int ms) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end) {
                if (pred()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            return pred();
        };

        // 2. Permanent HTTP 403 on /hub/desktop/poll fails login immediately (no infinite polling).
        {
            MockHubServer srv;
            srv.set_poll_force_status(403);
            const std::string token_path = make_temp_token_path();
            HubClient hub;
            hub.set_token_store_path(token_path);
            hub.set_url_opener([](const std::string&) { return true; });
            ASSERT_TRUE(hub.start("http://127.0.0.1:" + std::to_string(srv.port())));
            ASSERT_TRUE(hub.start_discord_login());
            ASSERT_TRUE(wait_for([&]() {
                return hub.snapshot().login.status == HubLoginStatus::Failed;
            }, 5000));
            ASSERT_FALSE(hub.snapshot().login.error.empty());
            hub.stop();
            std::error_code ec;
            fs::remove_all(fs::path(token_path).parent_path(), ec);
        }

        // 3. Transient HTTP 500 on /hub/desktop/poll enforces login_expires_steady_ms_ instead of looping forever.
        {
            MockHubServer srv;
            srv.set_poll_force_status(500);
            srv.set_start_expires_in(1);
            const std::string token_path = make_temp_token_path();
            HubClient hub;
            hub.set_token_store_path(token_path);
            hub.set_url_opener([](const std::string&) { return true; });
            ASSERT_TRUE(hub.start("http://127.0.0.1:" + std::to_string(srv.port())));
            ASSERT_TRUE(hub.start_discord_login());
            ASSERT_TRUE(wait_for([&]() {
                return hub.snapshot().login.status == HubLoginStatus::Failed;
            }, 5000));
            ASSERT_TRUE(hub.snapshot().login.error.find("timed out") != std::string::npos);
            hub.stop();
            std::error_code ec;
            fs::remove_all(fs::path(token_path).parent_path(), ec);
        }
    } TEST_END();

    TEST_CASE("HC7 Persistent WS reconnect, stability window, liveness watchdog, reconnect_now, and zero offline busy-spin") {
        const auto wait_for = [](const std::function<bool()>& pred, int ms) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end) {
                if (pred()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            return pred();
        };

        // 1. Offline with presence_dirty_ = true sleeps cleanly (no 100% CPU busy-spin) and backs off.
        {
            uint16_t closed_port = 0u;
            {
                auto tmp = net::TcpListener::listen(0, true);
                ASSERT_TRUE(tmp != nullptr);
                closed_port = tmp->port();
            }
            const std::string token_path = make_temp_token_path();
            HubClient hub;
            hub.set_token_store_path(token_path);
            hub.send_presence(HubPresence{"look", "", 0, false});
            ASSERT_TRUE(hub.start("http://127.0.0.1:" + std::to_string(closed_port)));
            ASSERT_TRUE(wait_for([&]() { return hub.snapshot().reconnect_attempt >= 1u; }, 3000));
            const uint64_t iters_before = hub.worker_iterations_for_test();
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            const uint64_t iters_after = hub.worker_iterations_for_test();
            ASSERT_TRUE(iters_after - iters_before < 15u);
            ASSERT_TRUE(hub.snapshot().next_retry_steady_ms > 0u);
            hub.stop();
            std::error_code ec;
            fs::remove_all(fs::path(token_path).parent_path(), ec);
        }

        // 2. reconnect_now() wakes sleeping worker immediately; immediate close after HTTP 101 does NOT reset backoff.
        {
            MockHubServer srv;
            srv.set_ws_reject_upgrade(true);
            const std::string token_path = make_temp_token_path();
            HubClient hub;
            hub.set_token_store_path(token_path);
            HubClient::WsTimings timings{};
            timings.ping_interval_ms = 80u;
            timings.liveness_timeout_ms = 240u;
            timings.stability_window_ms = 500u;
            timings.min_wake_gap_ms = 10u;
            timings.backoff_override_base_ms = 4000u;  // long sleep so only reconnect_now() can wake fast
            hub.set_ws_timings_for_test(timings);

            ASSERT_TRUE(hub.start("http://127.0.0.1:" + std::to_string(srv.port())));
            ASSERT_TRUE(wait_for([&]() {
                const auto s = hub.snapshot();
                return s.ws_status == HubWsStatus::Disconnected && s.reconnect_attempt >= 1u;
            }, 3000));

            // Server returns; reconnect_now() wakes immediately without waiting 4s!
            srv.set_ws_reject_upgrade(false);
            hub.reconnect_now();
            ASSERT_TRUE(wait_for([&]() {
                const auto s = hub.snapshot();
                return s.ws_status == HubWsStatus::Connected && s.online_count == 2;
            }, 1500));
            hub.stop();
            std::error_code ec;
            fs::remove_all(fs::path(token_path).parent_path(), ec);
        }

        // 3. Immediate close after HTTP 101 keeps climbing reconnect_attempt (never resets before stability window).
        {
            MockHubServer srv;
            srv.set_ws_close_immediately(true);
            const std::string token_path = make_temp_token_path();
            HubClient hub;
            hub.set_token_store_path(token_path);
            HubClient::WsTimings timings{};
            timings.stability_window_ms = 2000u;
            timings.backoff_override_base_ms = 30u;
            hub.set_ws_timings_for_test(timings);

            ASSERT_TRUE(hub.start("http://127.0.0.1:" + std::to_string(srv.port())));
            ASSERT_TRUE(wait_for([&]() { return hub.snapshot().reconnect_attempt >= 3u; }, 4000));
            ASSERT_TRUE(srv.ws_accept_count() >= 3);
            hub.stop();
            std::error_code ec;
            fs::remove_all(fs::path(token_path).parent_path(), ec);
        }

        // 4. Silent half-open drop (server ignores pings without closing TCP): watchdog disconnects,
        //    clears stale online_count, and auto-reconnects; signed-in reconnect without play_pass refreshes /me.
        {
            MockHubServer srv;
            srv.set_ws_ignore_pings(true);
            srv.set_me_fail_once(true);
            const std::string token_path = make_temp_token_path();
            const std::string origin = "http://127.0.0.1:" + std::to_string(srv.port());
            ASSERT_TRUE(hub_token_store_save_for_origin(token_path, origin, MockHubServer::kSessionToken));

            HubClient hub;
            hub.set_token_store_path(token_path);
            HubClient::WsTimings timings{};
            timings.ping_interval_ms = 80u;
            timings.liveness_timeout_ms = 220u;
            timings.stability_window_ms = 1000u;
            timings.backoff_override_base_ms = 40u;
            hub.set_ws_timings_for_test(timings);

            ASSERT_TRUE(hub.start(origin));
            ASSERT_TRUE(wait_for([&]() { return srv.ws_accept_count() >= 2; }, 4000));
            ASSERT_TRUE(wait_for([&]() { return hub.play_pass().valid() && srv.me_count() >= 2; }, 4000));
            hub.stop();
            std::error_code ec;
            fs::remove_all(fs::path(token_path).parent_path(), ec);
        }
    } TEST_END();

    TEST_CASE("HC8 HubChatPanel3D shows Offline status bar and clickable Retry button even when chat history exists") {
        ui_3d::HubChatPanel3D panel;
        panel.set_messages({
            ui_3d::HubChatLineView{"1", "12:00", "Alice", "Hello lobby!", ui_3d::HubClientPlatform::Desktop, false, true, false},
            ui_3d::HubChatLineView{"2", "12:01", "Bob", "Ready to play", ui_3d::HubClientPlatform::Web, false, true, false},
        });
        int retries = 0;
        ui_3d::HubAccountView acct{};
        acct.signed_in = true;
        acct.display_name = "DChadd";
        acct.hub_connected = false;
        acct.connection_status = "Offline - Reconnecting...";
        acct.retry_in_ms = 4000u;
        acct.on_retry_reconnect = [&retries]() { ++retries; };
        panel.set_account(acct);

        const LayoutRect bounds{0, 0, 380, 440};
        const ui_3d::HubChatPanelLayout lay =
            ui_3d::HubChatPanel3D::compute_layout(bounds, ui_3d::HubChatPanelStyle::DockedCard, true, false, true);
        ASSERT_TRUE(lay.offline_bar.w > 0 && lay.offline_bar.h > 0);
        ASSERT_TRUE(lay.retry_btn.w > 0 && lay.retry_btn.h > 0);

        const int32_t cx = lay.retry_btn.x + lay.retry_btn.w / 2;
        const int32_t cy = lay.retry_btn.y + lay.retry_btn.h / 2;
        ASSERT_TRUE(panel.on_mouse_down(cx, cy, SDL_BUTTON_LEFT, bounds, ui_3d::HubChatPanelStyle::DockedCard));
        (void)panel.on_mouse_up(cx, cy, SDL_BUTTON_LEFT, bounds, ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_EQ(retries, 1);

        // Once connected, offline_bar / retry_btn are absent and clicking there does not fire retry.
        acct.hub_connected = true;
        panel.set_account(acct);
        (void)panel.on_mouse_down(cx, cy, SDL_BUTTON_LEFT, bounds, ui_3d::HubChatPanelStyle::DockedCard);
        (void)panel.on_mouse_up(cx, cy, SDL_BUTTON_LEFT, bounds, ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_EQ(retries, 1);
    } TEST_END();

    TEST_CASE("HC9 HubClient room_colors / room_colors_sync wire encoding, parsing, and live loopback host-to-guest sync") {
        // 1. Pure encoders & parser match Ants & Uncles JSON wire format.
        CustomTeamColors custom{};
        custom[0] = assets::ColorRGBA{0x9B, 0x59, 0xB6, 255};
        custom[2] = assets::ColorRGBA{0x06, 0xB6, 0xD4, 255};
        ASSERT_EQ(hub_format_color_hex(*custom[0]), std::string("#9b59b6"));
        const std::string enc = hub_encode_room_colors_json("room-1", custom);
        ASSERT_EQ(enc, std::string("{\"t\":\"room_colors\",\"room\":\"room-1\",\"colors\":[\"#9b59b6\",\"\",\"#06b6d4\",\"\"]}"));
        ASSERT_EQ(hub_encode_room_colors_sync_json("room-1"), std::string("{\"t\":\"room_colors_sync\",\"room\":\"room-1\"}"));
        ASSERT_EQ(hub_encode_room_colors_sync_json(""), std::string("{\"t\":\"room_colors_sync\",\"room\":\"\"}"));

        HubSnapshot snap;
        ASSERT_TRUE(hub_parse_ws_message(enc, snap, 1000u));
        ASSERT_EQ(snap.room_colors_room, std::string("room-1"));
        ASSERT_EQ(snap.room_colors_generation, uint64_t{1u});
        ASSERT_TRUE(snap.room_colors[0].has_value() && snap.room_colors[0]->r == 0x9Bu && snap.room_colors[0]->b == 0xB6u);
        ASSERT_FALSE(snap.room_colors[1].has_value());
        ASSERT_TRUE(snap.room_colors[2].has_value() && snap.room_colors[2]->r == 0x06u && snap.room_colors[2]->g == 0xB6u);
        ASSERT_FALSE(snap.room_colors[3].has_value());

        // Malformed hex strings are sanitized to empty; invalid room code is ignored.
        ASSERT_TRUE(hub_parse_ws_message(
            "{\"t\":\"room_colors\",\"room\":\"bad room!\",\"colors\":[\"#ff0000\",\"\",\"\",\"\"]}", snap, 1100u));
        ASSERT_EQ(snap.room_colors_generation, uint64_t{1u});

        // 2. Live loopback host broadcasts room_colors; guest joins with room_colors_sync and receives exact colors.
        MockHubServer srv;
        ASSERT_TRUE(srv.port() != 0u);
        const std::string origin = "http://127.0.0.1:" + std::to_string(srv.port());
        const auto wait_for = [](const std::function<bool()>& pred, int ms) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end) {
                if (pred()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            return pred();
        };

        const std::string host_tok_path = make_temp_token_path();
        ASSERT_TRUE(hub_token_store_save_for_origin(host_tok_path, origin, MockHubServer::kSessionToken));
        HubClient host_hub;
        host_hub.set_token_store_path(host_tok_path);
        ASSERT_TRUE(host_hub.start(origin));
        ASSERT_TRUE(wait_for([&]() { return host_hub.signed_in() && host_hub.snapshot().ws_status == HubWsStatus::Connected; }, 4000));

        host_hub.send_room_colors("p1-demo", custom);
        ASSERT_TRUE(wait_for([&]() {
            const auto s = host_hub.snapshot();
            return s.room_colors_room == "p1-demo" && s.room_colors[0].has_value() && s.room_colors[0]->r == 0x9Bu;
        }, 4000));

        // Unauthenticated guest subscribes via room_colors_sync and receives host's colors; guest send_room_colors never sends unauth write.
        const std::string guest_tok_path = make_temp_token_path();
        HubClient guest_hub;
        guest_hub.set_token_store_path(guest_tok_path);
        ASSERT_TRUE(guest_hub.start(origin));
        ASSERT_TRUE(wait_for([&]() { return guest_hub.snapshot().ws_status == HubWsStatus::Connected; }, 4000));

        guest_hub.send_room_colors_sync("p1-demo");
        ASSERT_TRUE(wait_for([&]() {
            const auto s = guest_hub.snapshot();
            return s.room_colors_room == "p1-demo" &&
                   s.room_colors[0].has_value() && s.room_colors[0]->r == 0x9Bu &&
                   s.room_colors[2].has_value() && s.room_colors[2]->g == 0xB6u;
        }, 4000));

        guest_hub.send_room_colors("p1-demo", CustomTeamColors{});
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        ASSERT_EQ(srv.unauth_room_colors_count(), 0);

        // Leaving room unsubscribes cleanly and resets local snapshot room colors.
        guest_hub.send_room_colors_sync("");
        ASSERT_TRUE(guest_hub.snapshot().room_colors_room.empty());
        ASSERT_FALSE(guest_hub.snapshot().room_colors[0].has_value());
        ASSERT_TRUE(wait_for([&]() { return srv.last_room_colors_room().empty(); }, 3000));

        host_hub.stop();
        guest_hub.stop();
        std::error_code ec;
        fs::remove_all(fs::path(host_tok_path).parent_path(), ec);
        fs::remove_all(fs::path(guest_tok_path).parent_path(), ec);
    } TEST_END();

    TEST_CASE("HC10 HubTextFrameParser preserves payloads across buffer compaction (offset_ > 4096)") {
        auto make_unmasked_frame = [](uint8_t opcode, const std::string& body, bool fin = true) {
            std::vector<uint8_t> out;
            out.push_back(static_cast<uint8_t>((fin ? 0x80u : 0x00u) | (opcode & 0x0Fu)));
            if (body.size() < 126u) {
                out.push_back(static_cast<uint8_t>(body.size()));
            } else {
                out.push_back(126u);
                out.push_back(static_cast<uint8_t>((body.size() >> 8u) & 0xFFu));
                out.push_back(static_cast<uint8_t>(body.size() & 0xFFu));
            }
            out.insert(out.end(), body.begin(), body.end());
            return out;
        };

        const std::string p1(2500u, 'A');
        const std::string p2(2500u, 'B');  // crossing offset_ > 4096 triggers buf_.erase(...)
        const std::string p3 = "ping-4096-boundary";
        const std::string p4 = "tail-text-payload";

        std::vector<uint8_t> stream;
        for (const auto& f : {make_unmasked_frame(0x1u, p1), make_unmasked_frame(0x1u, p2),
                              make_unmasked_frame(0x9u, p3), make_unmasked_frame(0x1u, p4)}) {
            stream.insert(stream.end(), f.begin(), f.end());
        }

        HubTextFrameParser parser;
        parser.feed(stream.data(), stream.size());

        auto ev1 = parser.next();
        ASSERT_EQ(ev1.type, HubTextFrameParser::EventType::Text);
        ASSERT_EQ(ev1.text, p1);

        auto ev2 = parser.next();
        ASSERT_EQ(ev2.type, HubTextFrameParser::EventType::Text);
        ASSERT_EQ(ev2.text, p2);

        auto ev3 = parser.next();
        ASSERT_EQ(ev3.type, HubTextFrameParser::EventType::Ping);
        ASSERT_EQ(std::string(ev3.payload.begin(), ev3.payload.end()), p3);

        auto ev4 = parser.next();
        ASSERT_EQ(ev4.type, HubTextFrameParser::EventType::Text);
        ASSERT_EQ(ev4.text, p4);

        auto ev5 = parser.next();
        ASSERT_EQ(ev5.type, HubTextFrameParser::EventType::NeedMore);
    } TEST_END();

    TEST_CASE("HC11 Hub presence validation and encoding match hub/presence.py parse_here rules") {
        // Map file and room code validation.
        ASSERT_TRUE(hub_is_valid_map_file("TREASURE.LVL"));
        ASSERT_TRUE(hub_is_valid_map_file("Bomb Island.lvl"));
        ASSERT_FALSE(hub_is_valid_map_file(""));
        ASSERT_FALSE(hub_is_valid_map_file(".lvl"));
        ASSERT_FALSE(hub_is_valid_map_file(".hidden.lvl"));
        ASSERT_FALSE(hub_is_valid_map_file("../TREASURE.LVL"));
        ASSERT_FALSE(hub_is_valid_map_file("TREASURE"));
        ASSERT_FALSE(hub_is_valid_map_file("CON.LVL"));
        ASSERT_FALSE(hub_is_valid_map_file("nul.lvl"));
        ASSERT_FALSE(hub_is_valid_map_file(" com1 .lvl"));
        ASSERT_FALSE(hub_is_valid_map_file("LPT9.LVL"));
        ASSERT_TRUE(hub_is_valid_map_file("COM0.LVL"));

        ASSERT_TRUE(hub_is_valid_room_code("k7m2xq"));
        ASSERT_TRUE(hub_is_valid_room_code("room-1_a"));
        ASSERT_FALSE(hub_is_valid_room_code(""));
        ASSERT_FALSE(hub_is_valid_room_code("ROOM-1"));
        ASSERT_FALSE(hub_is_valid_room_code("room 1"));
        ASSERT_FALSE(hub_is_valid_room_code(std::string(33u, 'a')));

        // 1. "look" strips invalid map, pub, solo, code, and seat counts.
        HubPresence look_dirty{"look", "../bad/map", 0, true, true, "ROOM-1", 2, 4};
        const std::string look_json = hub_encode_here_json(look_dirty);
        ASSERT_EQ(look_json, std::string("{\"t\":\"here\",\"at\":\"look\"}"));

        // 2. Solo play omits "pub" (hub checks pub===false before solo===true) and drops invalid maps.
        HubPresence solo_ok{"play", "TREASURE.LVL", 0, false, true};
        const std::string solo_json = hub_encode_here_json(solo_ok);
        ASSERT_TRUE(solo_json.find("\"at\":\"play\"") != std::string::npos);
        ASSERT_TRUE(solo_json.find("\"solo\":true") != std::string::npos);
        ASSERT_TRUE(solo_json.find("\"map\":\"TREASURE.LVL\"") != std::string::npos);
        ASSERT_TRUE(solo_json.find("\"pub\"") == std::string::npos);

        HubPresence solo_bad_map{"play", "CON.LVL", 0, false, true};
        const std::string solo_bad_json = hub_encode_here_json(solo_bad_map);
        ASSERT_EQ(solo_bad_json, std::string("{\"t\":\"here\",\"at\":\"play\",\"solo\":true}"));

        // 3. Private wait/play never leaks map, code, slot, or seat counts.
        HubPresence priv_wait{"wait", "SECRET.LVL", 3, false, false, "room-3", 2, 4};
        ASSERT_EQ(hub_encode_here_json(priv_wait), std::string("{\"t\":\"here\",\"at\":\"wait\",\"pub\":false}"));
        HubPresence priv_play{"play", "SECRET.LVL", 3, false, false, "room-3", 2, 4};
        ASSERT_EQ(hub_encode_here_json(priv_play), std::string("{\"t\":\"here\",\"at\":\"play\",\"pub\":false}"));

        // 4. Public wait emits code only when lowercase-valid; omits code when empty or uppercase.
        HubPresence pub_wait{"wait", "ISLANDS.LVL", 2, true, false, "room-2", 2, 4};
        const std::string pub_wait_json = hub_encode_here_json(pub_wait);
        ASSERT_TRUE(pub_wait_json.find("\"at\":\"wait\"") != std::string::npos);
        ASSERT_TRUE(pub_wait_json.find("\"pub\":true") != std::string::npos);
        ASSERT_TRUE(pub_wait_json.find("\"map\":\"ISLANDS.LVL\"") != std::string::npos);
        ASSERT_TRUE(pub_wait_json.find("\"n\":2") != std::string::npos);
        ASSERT_TRUE(pub_wait_json.find("\"of\":4") != std::string::npos);
        ASSERT_TRUE(pub_wait_json.find("\"code\":\"room-2\"") != std::string::npos);
        ASSERT_TRUE(pub_wait_json.find("\"slot\":2") != std::string::npos);

        HubPresence pub_wait_upper{"wait", "ISLANDS.LVL", 0, true, false, "ROOM-2", 4, 4};
        const std::string pub_wait_upper_json = hub_encode_here_json(pub_wait_upper);
        ASSERT_TRUE(pub_wait_upper_json.find("\"pub\":true") != std::string::npos);
        ASSERT_TRUE(pub_wait_upper_json.find("\"code\"") == std::string::npos);
        ASSERT_TRUE(pub_wait_upper_json.find("\"n\":4") != std::string::npos);
        ASSERT_TRUE(pub_wait_upper_json.find("\"of\":4") != std::string::npos);

        // 5. Public play omits code and "of"; watch emits pub + valid map only.
        HubPresence pub_play{"play", "SMALL.LVL", 1, true, false, "room-1", 3, 4};
        const std::string pub_play_json = hub_encode_here_json(pub_play);
        ASSERT_TRUE(pub_play_json.find("\"at\":\"play\"") != std::string::npos);
        ASSERT_TRUE(pub_play_json.find("\"pub\":true") != std::string::npos);
        ASSERT_TRUE(pub_play_json.find("\"map\":\"SMALL.LVL\"") != std::string::npos);
        ASSERT_TRUE(pub_play_json.find("\"n\":3") != std::string::npos);
        ASSERT_TRUE(pub_play_json.find("\"code\"") == std::string::npos);
        ASSERT_TRUE(pub_play_json.find("\"of\"") == std::string::npos);

        HubPresence watch_pub{"watch", "TREASURE.LVL", 1, true, false, "room-1", 2, 4};
        const std::string watch_json = hub_encode_here_json(watch_pub);
        ASSERT_EQ(watch_json, std::string("{\"t\":\"here\",\"at\":\"watch\",\"pub\":true,\"map\":\"TREASURE.LVL\"}"));
    } TEST_END();

    TEST_CASE("HC12 hub_presence_for_room gates joinability on open seats, starting, leader, and visibility") {
        auto make_public_room = []() {
            net::RoomMsg r{};
            r.flags = static_cast<uint8_t>(net::kRoomLeaderStarts | net::kRoomLobby | net::kRoomPublic);
            r.map_name = "TREASURE.LVL";
            r.leader = 0u;
            r.you = 0u;
            r.slots[0].state = net::SlotState::Client;
            r.slots[0].name = "Host";
            r.slots[0].platform = net::kOsMacos;
            r.slots[0].rtt_ms = 24u;
            r.plan = {net::PlanKind::Open, net::PlanKind::Open, net::PlanKind::Easy, net::PlanKind::Nobody};
            return r;
        };

        // 1. Open public lobby advertises code, slot, and accurate n/of (excluding Nobody).
        {
            const net::RoomMsg r = make_public_room();
            const HubPresence p = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(p.at, std::string("wait"));
            ASSERT_TRUE(p.is_public);
            ASSERT_EQ(p.map, std::string("TREASURE.LVL"));
            ASSERT_EQ(p.players, 2);
            ASSERT_EQ(p.capacity, 3);
            ASSERT_EQ(p.code, std::string("room-2"));
            ASSERT_EQ(p.slot, 2);
        }

        // 2. Full public lobby (open_colors == 0) stays public wait with n/of, but omits code and slot.
        {
            net::RoomMsg r = make_public_room();
            r.plan[1] = net::PlanKind::Hard;
            const HubPresence p = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(p.at, std::string("wait"));
            ASSERT_TRUE(p.is_public);
            ASSERT_EQ(p.players, 3);
            ASSERT_EQ(p.capacity, 3);
            ASSERT_TRUE(p.code.empty());
            ASSERT_EQ(p.slot, 0);
        }

        // 3. Starting public lobby omits code and slot.
        {
            net::RoomMsg r = make_public_room();
            r.flags = static_cast<uint8_t>(r.flags | net::kRoomStarting);
            const HubPresence p = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(p.at, std::string("wait"));
            ASSERT_TRUE(p.is_public);
            ASSERT_TRUE(p.code.empty());
            ASSERT_EQ(p.slot, 0);
        }

        // 4. A browser player on the results screen does not lock the other open seats.
        {
            net::RoomMsg r = make_public_room();
            r.slots[1].state = net::SlotState::Client;
            r.slots[1].name = "WebGuest";
            r.slots[1].platform = static_cast<uint8_t>(net::kPlatformBrowser | net::kOsMacos);
            r.slots[1].rtt_ms = 30u;
            r.in_game = static_cast<uint8_t>(1u << 1u);
            r.plan[2] = net::PlanKind::Open;
            const HubPresence p = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(p.at, std::string("wait"));
            ASSERT_TRUE(p.is_public);
            ASSERT_EQ(p.code, std::string("room-2"));
            ASSERT_EQ(p.slot, 2);
        }

        // 5. The open seat is advertised before and after a desktop guest reconnects.
        {
            net::RoomMsg r = make_public_room();
            r.slots[1].state = net::SlotState::Client;
            r.slots[1].name = "DeskGuest";
            r.slots[1].platform = net::kOsWindows;
            r.slots[1].rtt_ms = net::kRttUnknown;
            r.in_game = static_cast<uint8_t>(1u << 1u);
            r.plan[2] = net::PlanKind::Open;
            const HubPresence reserved = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(reserved.code, std::string("room-2"));
            ASSERT_EQ(reserved.slot, 2);

            r.slots[1].rtt_ms = 42u;
            const HubPresence active = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(active.code, std::string("room-2"));
            ASSERT_EQ(active.slot, 2);
        }

        // 6. No leader, unseated client, or unpopulated RoomMsg never advertises a joinable room.
        {
            net::RoomMsg r = make_public_room();
            r.leader = net::kNoLeader;
            const HubPresence no_leader = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(no_leader.at, std::string("wait"));
            ASSERT_TRUE(no_leader.code.empty());

            const HubPresence unseated = hub_presence_for_room(make_public_room(), "room-2", 255u);
            ASSERT_EQ(unseated.at, std::string("look"));

            net::RoomMsg empty_room{};
            const HubPresence not_in_room = hub_presence_for_room(empty_room, "room-2", 0u);
            ASSERT_EQ(not_in_room.at, std::string("look"));
        }

        // 7. Private or non-lobby room drops map, code, slot, and seat counts.
        {
            net::RoomMsg r = make_public_room();
            r.flags = static_cast<uint8_t>(net::kRoomLeaderStarts | net::kRoomLobby);
            const HubPresence priv = hub_presence_for_room(r, "room-2", 0u);
            ASSERT_EQ(priv.at, std::string("wait"));
            ASSERT_FALSE(priv.is_public);
            ASSERT_TRUE(priv.map.empty());
            ASSERT_TRUE(priv.code.empty());
            ASSERT_EQ(priv.slot, 0);
        }
    } TEST_END();

    std::cout << "\nhub client: " << g_test_count << " tests, " << g_assert_count << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
