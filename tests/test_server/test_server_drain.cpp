// Tests of /healthz and /readyz on the WebSocket port, and graceful drain mode (POST /drain on the authenticated control door + SIGUSR2).
#include "server_fixtures.hpp"

namespace {

ctl::HttpRequest make_ctl_req(const std::string& method, const std::string& path, const std::string& body = std::string()) {
    ctl::HttpRequest r;
    r.method = method;
    r.path = path;
    r.body = body;
    return r;
}

ctl::JsonValue parse_json_or_null(const std::string& text) {
    ctl::JsonValue v;
    std::string why;
    return ctl::parse_json(text, v, &why) ? v : ctl::JsonValue::make_null();
}

#ifndef _WIN32

struct RawHttpReply {
    int status{0};
    std::string raw;
    std::string headers;
    std::string body;
};

RawHttpReply raw_http_call(uint16_t port, const std::string& request_bytes) {
    RawHttpReply out;
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return out;
    sockaddr_in a;
    std::memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        ::close(s);
        return out;
    }
    ::send(s, request_bytes.data(), request_bytes.size(), 0);
    char buf[4096];
    for (;;) {
        const ssize_t n = ::recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out.raw.append(buf, static_cast<size_t>(n));
    }
    ::close(s);
    if (out.raw.compare(0, 9, "HTTP/1.1 ") == 0) out.status = std::atoi(out.raw.c_str() + 9);
    const size_t split = out.raw.find("\r\n\r\n");
    if (split != std::string::npos) {
        out.headers = out.raw.substr(0, split);
        out.body = out.raw.substr(split + 4);
    }
    return out;
}

RawHttpReply ws_get(uint16_t port, const std::string& path) {
    return raw_http_call(port, "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
}

RawHttpReply ctl_http_call(uint16_t port, const std::string& method, const std::string& path, const std::string& auth_header, const std::string& body = std::string(), bool send_content_length = true) {
    std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n";
    if (!auth_header.empty()) req += "Authorization: " + auth_header + "\r\n";
    if (send_content_length && (method == "POST" || !body.empty())) {
        if (!body.empty()) req += "Content-Type: application/json\r\n";
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n" + body;
    return raw_http_call(port, req);
}

uint16_t free_loopback_port() {
    auto listener = net::TcpListener::listen(0, true);
    return listener != nullptr ? listener->port() : uint16_t{0};
}

uint32_t drain_wall_ms() {
    static const auto start = std::chrono::steady_clock::now();
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()) + 1000u;
}

bool drain_port_accepts(uint16_t port, uint32_t timeout_ms) {
    const uint32_t end = drain_wall_ms() + timeout_ms;
    while (static_cast<int32_t>(drain_wall_ms() - end) < 0) {
        auto c = net::TcpConnection::connect("127.0.0.1", port);
        for (int i = 0; i < 100 && c != nullptr && c->state() == net::Connection::State::Connecting; ++i) {
            std::vector<uint8_t> nothing;
            c->poll(nothing);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (c != nullptr && c->is_open()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    return false;
}

#ifdef ANTS_SERVER_BINARY

struct DrainServerProcess {
    pid_t pid{-1};
    bool start(const std::vector<std::string>& args, const std::string& secret, const std::string& log_file) {
        std::vector<std::string> storage;
        storage.push_back(ANTS_SERVER_BINARY);
        for (const std::string& a : args) storage.push_back(a);
        std::vector<char*> argv;
        for (std::string& a : storage) argv.push_back(&a[0]);
        argv.push_back(nullptr);
        pid = ::fork();
        if (pid < 0) return false;
        if (pid == 0) {
            const int fd = ::open(log_file.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
            if (fd >= 0) {
                ::dup2(fd, 1);
                ::dup2(fd, 2);
                ::close(fd);
            }
            ::setenv("ANTS_SERVER_SECRET", secret.c_str(), 1);
            ::execv(argv[0], argv.data());
            ::_exit(127);
        }
        return true;
    }
    bool alive() const {
        if (pid <= 0) return false;
        int status = 0;
        return ::waitpid(pid, &status, WNOHANG) == 0;
    }
    int64_t wait_exit(uint32_t timeout_ms, int& status) {
        const auto began = std::chrono::steady_clock::now();
        for (;;) {
            const pid_t r = ::waitpid(pid, &status, WNOHANG);
            const int64_t took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
            if (r == pid) {
                pid = -1;
                return took;
            }
            if (took > static_cast<int64_t>(timeout_ms)) return -1;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    void signal_it(int sig) {
        if (pid > 0) ::kill(pid, sig);
    }
    ~DrainServerProcess() {
        if (pid > 0) {
            ::kill(pid, SIGKILL);
            int status = 0;
            ::waitpid(pid, &status, 0);
        }
    }
};

struct DrainRealWorld : LinkSource {
    uint16_t port{0};
    std::string maps;
    std::vector<std::unique_ptr<net::TcpConnection>> links;
    std::vector<std::unique_ptr<RClient>> clients;

    net::Connection* open_link() override {
        links.push_back(net::TcpConnection::connect("127.0.0.1", port));
        return links.back().get();
    }
    RClient& connect(const std::string& name, const std::string& room) {
        net::Connection* end = open_link();
        clients.push_back(std::make_unique<RClient>());
        RClient& c = *clients.back();
        c.name = name;
        c.room = room;
        c.start(end, static_cast<uint32_t>(clients.size()) * 7919u);
        return c;
    }
    void step() {
        for (auto& c : clients) c->update(drain_wall_ms(), maps, *this);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    bool until(const std::function<bool()>& cond, uint32_t timeout_ms) {
        const uint32_t end = drain_wall_ms() + timeout_ms;
        while (static_cast<int32_t>(drain_wall_ms() - end) < 0) {
            if (cond()) return true;
            step();
        }
        return cond();
    }
};

std::string read_log_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

#endif  // ANTS_SERVER_BINARY
#endif  // _WIN32

}  // namespace

void run_drain_tests() {
    TEST_CASE("drain_ws_healthz_and_readyz_handshake") {
        World w;
        net::WsServerOptions opts;
        opts.more_status.emplace_back("/healthz", []() { return std::string("{\"ok\":true}"); });
        opts.custom_status.emplace_back("/readyz", [&]() {
            net::WsStatusResponse r;
            r.status = readiness_json(w.mgr, r.body) ? 200 : 503;
            return r;
        });

        // Liveness /healthz returns 200 {"ok":true}
        const net::WsHandshakeResult h = net::ws_parse_handshake("GET /healthz HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", opts);
        ASSERT_EQ(h.status, net::WsHandshakeResult::Status::Answered);
        ASSERT_EQ(h.http_status, 200);
        ASSERT_TRUE(h.response.find("HTTP/1.1 200 OK\r\n") == 0);
        ASSERT_TRUE(h.response.find("Content-Type: application/json\r\n") != std::string::npos);
        ASSERT_TRUE(h.response.find("Cache-Control: no-store\r\n") != std::string::npos);
        ASSERT_TRUE(h.response.find("\r\n\r\n{\"ok\":true}") != std::string::npos);

        // Non-GET on /healthz and /readyz -> 405
        const net::WsHandshakeResult bad_method_h = net::ws_parse_handshake("POST /healthz HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n", opts);
        ASSERT_EQ(bad_method_h.status, net::WsHandshakeResult::Status::Rejected);
        ASSERT_EQ(bad_method_h.http_status, 405);
        const net::WsHandshakeResult bad_method_r = net::ws_parse_handshake("POST /readyz HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n", opts);
        ASSERT_EQ(bad_method_r.status, net::WsHandshakeResult::Status::Rejected);
        ASSERT_EQ(bad_method_r.http_status, 405);

        // Readiness when ready -> 200 {"ok":true,"restoring":0,"draining":false}
        const net::WsHandshakeResult r_ok = net::ws_parse_handshake("GET /readyz HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", opts);
        ASSERT_EQ(r_ok.status, net::WsHandshakeResult::Status::Answered);
        ASSERT_EQ(r_ok.http_status, 200);
        ASSERT_TRUE(r_ok.response.find("HTTP/1.1 200 OK\r\n") == 0);
        ASSERT_TRUE(r_ok.response.find("\r\n\r\n{\"ok\":true,\"restoring\":0,\"draining\":false}") != std::string::npos);

        // Readiness when draining -> 503 {"ok":false,"restoring":0,"draining":true}, while /healthz stays 200
        w.mgr.set_draining(true);
        const net::WsHandshakeResult r_drain = net::ws_parse_handshake("GET /readyz HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", opts);
        ASSERT_EQ(r_drain.status, net::WsHandshakeResult::Status::Answered);
        ASSERT_EQ(r_drain.http_status, 503);
        ASSERT_TRUE(r_drain.response.find("HTTP/1.1 503 Service Unavailable\r\n") == 0);
        ASSERT_TRUE(r_drain.response.find("Content-Type: application/json\r\n") != std::string::npos);
        ASSERT_TRUE(r_drain.response.find("\r\n\r\n{\"ok\":false,\"restoring\":0,\"draining\":true}") != std::string::npos);

        const net::WsHandshakeResult h_drain = net::ws_parse_handshake("GET /healthz HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", opts);
        ASSERT_EQ(h_drain.status, net::WsHandshakeResult::Status::Answered);
        ASSERT_EQ(h_drain.http_status, 200);

        // Invalid status code from custom_status -> 500
        net::WsServerOptions bad_opts;
        bad_opts.custom_status.emplace_back("/bad", []() { return net::WsStatusResponse{99, "{}"}; });
        const net::WsHandshakeResult r_bad = net::ws_parse_handshake("GET /bad HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", bad_opts);
        ASSERT_EQ(r_bad.status, net::WsHandshakeResult::Status::Rejected);
        ASSERT_EQ(r_bad.http_status, 500);
    } TEST_END();

    TEST_CASE("drain_readyz_returns_503_while_restoring_and_200_after") {
        ServerLimits limits;
        limits.reconnect = true;
        limits.resume_countdown_ms = 0;
        PWorld pw("drain_readyz_restore", limits);
        pw.start_server();
        RoomSpec spec = spec_of("RST-1", 2);
        spec.reconnect = true;
        spec.resume_countdown_ms = 0;
        ASSERT_TRUE(pw.mgr->create_room(spec, pw.server_now()).ok);
        RClient& a = pw.connect("Ann", "RST-1");
        RClient& b = pw.connect("Bob", "RST-1");
        ASSERT_TRUE(pw.until([&]() { return a.session != nullptr && b.session != nullptr && a.session->runner().next_turn_expected() >= 15; }, 15000));
        pw.stop_server(true);
        ASSERT_EQ(pw.kept_at_stop, size_t{1});

        // Restart without finishing restore slices yet: restoring_count() == 1 -> /readyz must return 503
        pw.start_server(500, false);
        ASSERT_EQ(pw.mgr->restoring_count(), size_t{1});
        std::string body;
        ASSERT_FALSE(readiness_json(*pw.mgr, body));
        ASSERT_EQ(body, std::string("{\"ok\":false,\"restoring\":1,\"draining\":false}"));

        // Drain while restoring -> still 503 with both restoring:1 and draining:true
        pw.mgr->set_draining(true);
        ASSERT_FALSE(readiness_json(*pw.mgr, body));
        ASSERT_EQ(body, std::string("{\"ok\":false,\"restoring\":1,\"draining\":true}"));
        pw.mgr->set_draining(false);

        // Finish restore slices -> restoring_count() == 0 -> /readyz flips to 200
        pw.finish_restore();
        ASSERT_EQ(pw.mgr->restoring_count(), size_t{0});
        ASSERT_TRUE(readiness_json(*pw.mgr, body));
        ASSERT_EQ(body, std::string("{\"ok\":true,\"restoring\":0,\"draining\":false}"));
    } TEST_END();

    TEST_CASE("drain_control_route_validation_and_idempotency") {
        World w;
        // Wrong method -> 405
        const ctl::HttpResponse get_r = handle_control(w.mgr, make_ctl_req("GET", "/drain"), w.now);
        ASSERT_EQ(get_r.status, 405);
        ASSERT_FALSE(w.mgr.draining());

        // Invalid JSON body -> 400 and does not enable drain
        const ctl::HttpResponse bad_r = handle_control(w.mgr, make_ctl_req("POST", "/drain", "not-json"), w.now);
        ASSERT_EQ(bad_r.status, 400);
        ASSERT_FALSE(w.mgr.draining());

        const ctl::HttpResponse arr_r = handle_control(w.mgr, make_ctl_req("POST", "/drain", "[1,2]"), w.now);
        ASSERT_EQ(arr_r.status, 400);
        ASSERT_FALSE(w.mgr.draining());

        // Valid empty body -> 200, draining true
        const ctl::HttpResponse ok_r = handle_control(w.mgr, make_ctl_req("POST", "/drain"), w.now);
        ASSERT_EQ(ok_r.status, 200);
        ASSERT_TRUE(w.mgr.draining());
        const ctl::JsonValue j = parse_json_or_null(ok_r.body);
        ASSERT_TRUE(j.get("ok").as_bool_or(false));
        ASSERT_TRUE(j.get("draining").as_bool_or(false));
        ASSERT_EQ(j.get("matches").as_int_or(-1), int64_t{0});
        ASSERT_EQ(j.get("restoring").as_int_or(-1), int64_t{0});

        // Idempotent second call with {} body -> 200
        const ctl::HttpResponse again_r = handle_control(w.mgr, make_ctl_req("POST", "/drain", "{}"), w.now);
        ASSERT_EQ(again_r.status, 200);
        const ctl::JsonValue j2 = parse_json_or_null(again_r.body);
        ASSERT_TRUE(j2.get("ok").as_bool_or(false));
        ASSERT_TRUE(j2.get("draining").as_bool_or(false));
    } TEST_END();

    TEST_CASE("drain_rejects_new_rooms_while_keeping_lobbies_matches_rejoins_and_rematches_alive") {
        ServerLimits limits;
        limits.demo_rooms = 6;
        limits.demo_lobbies = 6;
        limits.demo_map = "TINY.LVL";
        limits.demo_maps = {"TINY.LVL"};
        limits.reconnect = true;
        limits.resume_countdown_ms = 0;
        World w(limits);
        const fs::path replays_dir = temp_dir_for("drain_unit_replays");
        ReplayConfig rcfg;
        rcfg.dir = replays_dir.string();
        std::string why;
        ASSERT_TRUE(w.mgr.enable_replays(rcfg, true, why));

        // 1. Active control match (MATCH-1)
        RoomSpec ms = spec_of("MATCH-1", 2);
        ms.reconnect = true;
        ms.resume_countdown_ms = 0;
        ASSERT_TRUE(w.mgr.create_room(ms, w.now).ok);
        Client& ann = w.connect("Ann", "MATCH-1");
        Client& bob = w.connect("Bob", "MATCH-1");
        w.run(kPre + 3000);
        ASSERT_EQ(w.status("MATCH-1").state, RoomState::Running);
        ASSERT_TRUE(ann.session != nullptr && bob.session != nullptr);

        // 2. Existing waiting lobby (lob1) with 1 player
        Client& cara = w.connect_page("Cara", "lob1", lobby_block_of("TINY.LVL"));
        ASSERT_EQ(cara.lobby->phase(), net::ClientLobby::Phase::InRoom);
        ASSERT_EQ(w.status("lob1").state, RoomState::Waiting);

        // 3. Existing lobby match (rem1) that will finish and trigger a rematch during drain
        Client& dan_p = w.connect_page("Dan", "rem1", lobby_block_of("TINY.LVL"));
        Client& eve_p = w.connect_page("Eve", "rem1", std::nullopt);
        ASSERT_EQ(dan_p.lobby->phase(), net::ClientLobby::Phase::InRoom);
        ASSERT_EQ(eve_p.lobby->phase(), net::ClientLobby::Phase::InRoom);
        const net::SeatKey dan_key = dan_p.lobby->key();
        const net::SeatKey eve_key = eve_p.lobby->key();
        w.pages_ready();
        ASSERT_TRUE(dan_p.lobby->request_start(net::FillLevel::None));
        w.run(300);
        dan_p.end->close();
        eve_p.end->close();
        Client& dan_g = w.connect_game("Dan", "rem1", dan_key);
        Client& eve_g = w.connect_game("Eve", "rem1", eve_key);
        w.run(kPre + 3000);
        ASSERT_EQ(w.status("rem1").state, RoomState::Running);
        ASSERT_EQ(w.mgr.busy(w.now).matches, uint32_t{2});

        // Enter drain via POST /drain
        const ctl::HttpResponse dr = handle_control(w.mgr, make_ctl_req("POST", "/drain"), w.now);
        ASSERT_EQ(dr.status, 200);
        const ctl::JsonValue dj = parse_json_or_null(dr.body);
        ASSERT_TRUE(dj.get("ok").as_bool_or(false));
        ASSERT_TRUE(dj.get("draining").as_bool_or(false));
        ASSERT_EQ(dj.get("matches").as_int_or(-1), int64_t{2});
        ASSERT_EQ(dj.get("restoring").as_int_or(-1), int64_t{0});

        // Reject new control room -> 503
        const ctl::HttpResponse new_ctl = handle_control(w.mgr, make_ctl_req("POST", "/rooms", "{\"map\":\"TINY.LVL\",\"players\":2,\"code\":\"NEW-1\"}"), w.now);
        ASSERT_EQ(new_ctl.status, 503);
        RoomStatus tmp;
        ASSERT_FALSE(w.mgr.status("NEW-1", tmp, w.now));

        // Reject new public room -> NoSuchRoom
        Client& pub_new = w.connect_creating("PubNew", "pubnew1", block_of("TINY.LVL", 2));
        ASSERT_EQ(pub_new.lobby->phase(), net::ClientLobby::Phase::Rejected);
        ASSERT_EQ(pub_new.lobby->reject_reason(), net::RejectReason::NoSuchRoom);

        // Reject new lobby room -> NoSuchRoom
        Client& lob_new = w.connect_page("LobNew", "lobnew1", lobby_block_of("TINY.LVL"));
        ASSERT_EQ(lob_new.lobby->phase(), net::ClientLobby::Phase::Rejected);
        ASSERT_EQ(lob_new.lobby->reject_reason(), net::RejectReason::NoSuchRoom);

        // Reject new bot match
        std::string bot_code, bot_why;
        BotRefusal bot_refusal = BotRefusal::None;
        ASSERT_FALSE(w.mgr.start_bot_match(w.now, BotMatchSpec{}, bot_code, bot_why, &bot_refusal));
        ASSERT_EQ(bot_refusal, BotRefusal::Failed);

        // Existing waiting lobby still accepts joining players!
        Client& finn = w.connect_page("Finn", "lob1", std::nullopt);
        ASSERT_EQ(finn.lobby->phase(), net::ClientLobby::Phase::InRoom);
        ASSERT_EQ(w.status("lob1").joined, uint8_t{2});

        // Existing lobby match finishes by rules -> rematch lobby reopens normally during drain!
        ASSERT_TRUE(dan_g.session != nullptr && eve_g.session != nullptr);
        sim::Command q;
        q.type = sim::CommandType::Quit;
        q.issuer = dan_g.lobby->my_seat();
        ASSERT_TRUE(dan_g.session->submit(q));
        for (int i = 0; i < 400 && w.status("rem1").state == RoomState::Running; ++i) w.run(10);
        ASSERT_EQ(w.ended("rem1").state, RoomState::Finished);
        ASSERT_EQ(w.status("rem1").state, RoomState::Waiting);
        ASSERT_TRUE(w.status("rem1").lobby);
        ASSERT_EQ(w.mgr.rooms_reopened(), uint64_t{1});
        ASSERT_EQ(w.mgr.busy(w.now).matches, uint32_t{1});

        // Last active match ends -> busy().matches drops to 0
        sim::Command q2;
        q2.type = sim::CommandType::Quit;
        q2.issuer = bob.lobby->my_seat();
        ASSERT_TRUE(bob.session->submit(q2));
        for (int i = 0; i < 400 && w.status("MATCH-1").state == RoomState::Running; ++i) w.run(10);
        ASSERT_EQ(w.status("MATCH-1").state, RoomState::Finished);
        ASSERT_EQ(w.mgr.busy(w.now).matches, uint32_t{0});
    } TEST_END();

    TEST_CASE("drain_allows_player_rejoin_with_key_in_active_match") {
        ServerLimits limits;
        limits.reconnect = true;
        limits.resume_countdown_ms = 0;
        RWorld rw(limits);
        RoomSpec ms = spec_of("REJOIN-1", 2);
        ms.reconnect = true;
        ms.resume_countdown_ms = 0;
        ASSERT_TRUE(rw.mgr.create_room(ms, rw.now).ok);
        RClient& ann = rw.connect("Ann", "REJOIN-1");
        RClient& bob = rw.connect("Bob", "REJOIN-1");
        ASSERT_TRUE(rw.until([&]() { return ann.session != nullptr && bob.session != nullptr && rw.status("REJOIN-1").turns >= 20; }, 15000));

        // Enter drain mode while match is running
        const ctl::HttpResponse dr = handle_control(rw.mgr, make_ctl_req("POST", "/drain"), rw.now);
        ASSERT_EQ(dr.status, 200);
        ASSERT_TRUE(rw.mgr.draining());
        ASSERT_EQ(rw.mgr.busy(rw.now).matches, uint32_t{1});

        // Cut Ann's link: match pauses, Ann automatically reconnects with her key and catches up while draining!
        rw.cut(ann);
        ASSERT_TRUE(rw.until([&]() { return rw.status("REJOIN-1").paused; }, 5000));
        ASSERT_TRUE(rw.until([&]() { return !rw.status("REJOIN-1").paused && rw.status("REJOIN-1").rejoins >= 1; }, 15000));
        ASSERT_EQ(rw.status("REJOIN-1").state, RoomState::Running);
        ASSERT_TRUE(rw.status("REJOIN-1").absent.empty());
        ASSERT_EQ(rw.mgr.busy(rw.now).matches, uint32_t{1});

        // New rooms are still rejected while Ann & Bob play on
        const ctl::HttpResponse blocked = handle_control(rw.mgr, make_ctl_req("POST", "/rooms", "{\"map\":\"TINY.LVL\",\"players\":2,\"code\":\"BLOCK-2\"}"), rw.now);
        ASSERT_EQ(blocked.status, 503);
    } TEST_END();

#ifndef _WIN32
    TEST_CASE("drain_control_http_auth_enforced_over_loopback") {
        World w;
        const std::string secret = "drain-auth-secret-0123456789abcdef0123456789";
        auto http = ctl::HttpServer::listen(0, secret, true);
        ASSERT_TRUE(http != nullptr);
        const uint16_t port = http->port();

        std::atomic<bool> stop_pump{false};
        std::thread pump([&]() {
            while (!stop_pump.load()) {
                const uint32_t t = drain_wall_ms();
                http->update(t, [&](const ctl::HttpRequest& req) { return handle_control(w.mgr, req, t); });
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });

        // Unauthenticated POST /drain -> 401
        const RawHttpReply no_auth = ctl_http_call(port, "POST", "/drain", "");
        ASSERT_EQ(no_auth.status, 401);
        ASSERT_FALSE(w.mgr.draining());

        // Wrong Bearer secret -> 401
        const RawHttpReply bad_auth = ctl_http_call(port, "POST", "/drain", "Bearer wrong-secret-value");
        ASSERT_EQ(bad_auth.status, 401);
        ASSERT_FALSE(w.mgr.draining());

        // Unauthenticated GET /drain -> 401
        const RawHttpReply unauth_get = ctl_http_call(port, "GET", "/drain", "");
        ASSERT_EQ(unauth_get.status, 401);

        // Authenticated GET /drain -> 405
        const RawHttpReply auth_get = ctl_http_call(port, "GET", "/drain", "Bearer " + secret);
        ASSERT_EQ(auth_get.status, 405);
        ASSERT_FALSE(w.mgr.draining());

        // Authenticated POST /drain -> 200 and sets draining
        const RawHttpReply ok = ctl_http_call(port, "POST", "/drain", "Bearer " + secret);
        ASSERT_EQ(ok.status, 200);
        const ctl::JsonValue j = parse_json_or_null(ok.body);
        ASSERT_TRUE(j.get("ok").as_bool_or(false));
        ASSERT_TRUE(j.get("draining").as_bool_or(false));
        ASSERT_EQ(j.get("matches").as_int_or(-1), int64_t{0});
        ASSERT_EQ(j.get("restoring").as_int_or(-1), int64_t{0});

        stop_pump.store(true);
        pump.join();
        ASSERT_TRUE(w.mgr.draining());
    } TEST_END();

#ifdef ANTS_SERVER_BINARY
    TEST_CASE("drain_process_healthz_readyz_post_drain_and_clean_exit") {
        const fs::path root = temp_dir_for("drain_proc_post");
        const fs::path results = root / "results";
        const uint16_t tcp_port = free_loopback_port();
        const uint16_t ws_port = free_loopback_port();
        const uint16_t ctl_port = free_loopback_port();
        ASSERT_TRUE(tcp_port != 0 && ws_port != 0 && ctl_port != 0);
        const std::string secret = "proc-drain-secret-0123456789abcdef0123456789";
        const std::string log_file = (root / "server.log").string();
        const std::vector<std::string> args = {
            "--maps", maps_dir(),
            "--port", std::to_string(tcp_port),
            "--ws-port", std::to_string(ws_port),
            "--ctl-port", std::to_string(ctl_port),
            "--results-dir", results.string(),
            "--demo-rooms", "4",
            "--demo-map", "TINY.LVL",
            "--reconnect",
            "--start-countdown-seconds", "0",
            "--resume-countdown-seconds", "0",
        };

        DrainServerProcess server;
        ASSERT_TRUE(server.start(args, secret, log_file));
        ASSERT_TRUE(drain_port_accepts(tcp_port, 10000));
        ASSERT_TRUE(drain_port_accepts(ws_port, 5000));
        ASSERT_TRUE(drain_port_accepts(ctl_port, 5000));

        // 1. /healthz and /readyz on WS port
        const RawHttpReply hz = ws_get(ws_port, "/healthz");
        ASSERT_EQ(hz.status, 200);
        ASSERT_EQ(hz.body, std::string("{\"ok\":true}"));

        const RawHttpReply rz = ws_get(ws_port, "/readyz");
        ASSERT_EQ(rz.status, 200);
        ASSERT_EQ(rz.body, std::string("{\"ok\":true,\"restoring\":0,\"draining\":false}"));

        // 2. Verify the exact Dockerfile.server bash /dev/tcp HTTP/1.1 /healthz probe pattern succeeds
        const std::string probe_cmd =
            "bash -c \"exec 3<>/dev/tcp/127.0.0.1/" + std::to_string(tcp_port) +
            " && exec 4<>/dev/tcp/127.0.0.1/" + std::to_string(ws_port) +
            " && printf 'GET /healthz HTTP/1.1\\r\\nHost: 127.0.0.1\\r\\n\\r\\n' >&4"
            " && read -t 2 -r line <&4 && [[ \\$line == 'HTTP/1.1 200 '* ]]\"";
        ASSERT_EQ(std::system(probe_cmd.c_str()), 0);

        // 3. Unauthenticated POST /drain rejected with 401
        const RawHttpReply unauth = ctl_http_call(ctl_port, "POST", "/drain", "");
        ASSERT_EQ(unauth.status, 401);

        // 4. Create a room and run a real match so matches == 1
        const RawHttpReply mk = ctl_http_call(ctl_port, "POST", "/rooms", "Bearer " + secret,
            "{\"map\":\"TINY.LVL\",\"players\":2,\"code\":\"DR-1\",\"reconnect\":true,\"resume_countdown_seconds\":0}");
        ASSERT_EQ(mk.status, 201);
        DrainRealWorld rw;
        rw.port = tcp_port;
        rw.maps = maps_dir();
        RClient& a = rw.connect("Ann", "DR-1");
        ASSERT_TRUE(rw.until([&]() { return a.lobby->phase() == net::ClientLobby::Phase::InRoom; }, 10000));
        RClient& b = rw.connect("Bob", "DR-1");
        ASSERT_TRUE(rw.until([&]() { return a.session != nullptr && b.session != nullptr && a.session->runner().next_turn_expected() >= 20; }, 25000));

        // 5. Authenticated POST /drain while match runs -> 200 with matches: 1, restoring: 0
        const RawHttpReply dr = ctl_http_call(ctl_port, "POST", "/drain", "Bearer " + secret);
        ASSERT_EQ(dr.status, 200);
        const ctl::JsonValue dj = parse_json_or_null(dr.body);
        ASSERT_TRUE(dj.get("ok").as_bool_or(false));
        ASSERT_TRUE(dj.get("draining").as_bool_or(false));
        ASSERT_EQ(dj.get("matches").as_int_or(-1), int64_t{1});
        ASSERT_EQ(dj.get("restoring").as_int_or(-1), int64_t{0});

        // 6. While draining with active match: /healthz stays 200, /readyz returns 503, POST /rooms returns 503, process stays alive
        const RawHttpReply hz2 = ws_get(ws_port, "/healthz");
        ASSERT_EQ(hz2.status, 200);
        ASSERT_EQ(hz2.body, std::string("{\"ok\":true}"));

        const RawHttpReply rz2 = ws_get(ws_port, "/readyz");
        ASSERT_EQ(rz2.status, 503);
        ASSERT_EQ(rz2.body, std::string("{\"ok\":false,\"restoring\":0,\"draining\":true}"));

        const RawHttpReply blocked = ctl_http_call(ctl_port, "POST", "/rooms", "Bearer " + secret, "{\"map\":\"TINY.LVL\",\"players\":2,\"code\":\"DR-BLOCK\"}");
        ASSERT_EQ(blocked.status, 503);

        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        ASSERT_TRUE(server.alive());

        // 7. End the active match -> matches drops to 0 -> server exits cleanly with status 0
        const RawHttpReply closed = ctl_http_call(ctl_port, "DELETE", "/rooms/DR-1", "Bearer " + secret);
        ASSERT_EQ(closed.status, 200);

        int status = 0;
        const int64_t took = server.wait_exit(10000, status);
        ASSERT_TRUE(took >= 0);
        ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);

        const std::string log_text = read_log_text(log_file);
        ASSERT_TRUE(log_text.find("draining (control POST /drain)") != std::string::npos);
        ASSERT_TRUE(log_text.find("drain complete") != std::string::npos);
        ASSERT_TRUE(log_text.find("stopping") != std::string::npos);
    } TEST_END();

    TEST_CASE("drain_process_sigusr2_drains_and_exits_cleanly") {
        const fs::path root = temp_dir_for("drain_proc_sigusr2");
        const fs::path results = root / "results";
        const uint16_t tcp_port = free_loopback_port();
        const uint16_t ws_port = free_loopback_port();
        const uint16_t ctl_port = free_loopback_port();
        ASSERT_TRUE(tcp_port != 0 && ws_port != 0 && ctl_port != 0);
        const std::string secret = "proc-usr2-secret-0123456789abcdef0123456789";
        const std::string log_file = (root / "server.log").string();
        const std::vector<std::string> args = {
            "--maps", maps_dir(),
            "--port", std::to_string(tcp_port),
            "--ws-port", std::to_string(ws_port),
            "--ctl-port", std::to_string(ctl_port),
            "--results-dir", results.string(),
            "--reconnect",
            "--start-countdown-seconds", "0",
            "--resume-countdown-seconds", "0",
        };

        DrainServerProcess server;
        ASSERT_TRUE(server.start(args, secret, log_file));
        ASSERT_TRUE(drain_port_accepts(tcp_port, 10000));
        ASSERT_TRUE(drain_port_accepts(ws_port, 5000));
        ASSERT_TRUE(drain_port_accepts(ctl_port, 5000));

        // Start a running match so SIGUSR2 keeps the process alive until the match ends
        const RawHttpReply mk = ctl_http_call(ctl_port, "POST", "/rooms", "Bearer " + secret,
            "{\"map\":\"TINY.LVL\",\"players\":2,\"code\":\"DR-2\",\"reconnect\":true,\"resume_countdown_seconds\":0}");
        ASSERT_EQ(mk.status, 201);
        DrainRealWorld rw;
        rw.port = tcp_port;
        rw.maps = maps_dir();
        RClient& a = rw.connect("Ann", "DR-2");
        ASSERT_TRUE(rw.until([&]() { return a.lobby->phase() == net::ClientLobby::Phase::InRoom; }, 10000));
        RClient& b = rw.connect("Bob", "DR-2");
        ASSERT_TRUE(rw.until([&]() { return a.session != nullptr && b.session != nullptr && a.session->runner().next_turn_expected() >= 20; }, 25000));

        // Send SIGUSR2
        server.signal_it(SIGUSR2);

        // Wait until /readyz flips to 503 with draining:true
        bool saw_503 = false;
        const uint32_t deadline = drain_wall_ms() + 5000;
        while (static_cast<int32_t>(drain_wall_ms() - deadline) < 0) {
            const RawHttpReply rz = ws_get(ws_port, "/readyz");
            if (rz.status == 503 && rz.body == "{\"ok\":false,\"restoring\":0,\"draining\":true}") {
                saw_503 = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        ASSERT_TRUE(saw_503);
        ASSERT_TRUE(server.alive());

        // New room rejected with 503
        const RawHttpReply blocked = ctl_http_call(ctl_port, "POST", "/rooms", "Bearer " + secret, "{\"map\":\"TINY.LVL\",\"players\":2,\"code\":\"DR-2-NEW\"}");
        ASSERT_EQ(blocked.status, 503);

        // Close active match -> server drains and exits 0
        const RawHttpReply closed = ctl_http_call(ctl_port, "DELETE", "/rooms/DR-2", "Bearer " + secret);
        ASSERT_EQ(closed.status, 200);

        int status = 0;
        const int64_t took = server.wait_exit(10000, status);
        ASSERT_TRUE(took >= 0);
        ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);

        const std::string log_text = read_log_text(log_file);
        ASSERT_TRUE(log_text.find("draining (SIGUSR2)") != std::string::npos);
        ASSERT_TRUE(log_text.find("drain complete") != std::string::npos);
    } TEST_END();

    TEST_CASE("drain_process_idle_post_drain_returns_200_before_exiting") {
        const fs::path root = temp_dir_for("drain_proc_idle");
        const fs::path results = root / "results";
        const uint16_t tcp_port = free_loopback_port();
        const uint16_t ws_port = free_loopback_port();
        const uint16_t ctl_port = free_loopback_port();
        ASSERT_TRUE(tcp_port != 0 && ws_port != 0 && ctl_port != 0);
        const std::string secret = "proc-idle-secret-0123456789abcdef0123456789";
        const std::string log_file = (root / "server.log").string();
        const std::vector<std::string> args = {
            "--maps", maps_dir(),
            "--port", std::to_string(tcp_port),
            "--ws-port", std::to_string(ws_port),
            "--ctl-port", std::to_string(ctl_port),
            "--results-dir", results.string(),
        };

        DrainServerProcess server;
        ASSERT_TRUE(server.start(args, secret, log_file));
        ASSERT_TRUE(drain_port_accepts(ctl_port, 10000));

        // POST /drain with 0 matches must deliver the full 200 JSON reply cleanly before the server exits 0
        const RawHttpReply dr = ctl_http_call(ctl_port, "POST", "/drain", "Bearer " + secret);
        ASSERT_EQ(dr.status, 200);
        const ctl::JsonValue dj = parse_json_or_null(dr.body);
        ASSERT_TRUE(dj.get("ok").as_bool_or(false));
        ASSERT_TRUE(dj.get("draining").as_bool_or(false));
        ASSERT_EQ(dj.get("matches").as_int_or(-1), int64_t{0});
        ASSERT_EQ(dj.get("restoring").as_int_or(-1), int64_t{0});

        int status = 0;
        const int64_t took = server.wait_exit(10000, status);
        ASSERT_TRUE(took >= 0);
        ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    } TEST_END();
#endif  // ANTS_SERVER_BINARY
#endif  // _WIN32
}
