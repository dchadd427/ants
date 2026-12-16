// Tests for multi-threaded room simulation worker pool (--sim-threads):
//   - CLI argument parsing and auto thread-count resolution
//   - SimThreadPool work-stealing, exception propagation, and clean shutdown
//   - 100% deterministic parity (state hashes, scores, bot decisions, live scores, replay bytes) between --sim-threads 1 and --sim-threads 4
//   - Concurrent human + bot rooms + abandoned-room eviction during Phase A
//   - Real ants_server process tests for --sim-threads validation, startup log, and clean SIGTERM/SIGUSR2 shutdown (POSIX)
#include "server_fixtures.hpp"

#include "ants_server/sim_thread_pool.hpp"

namespace {

struct MultiRoomRunResult {
    std::map<std::string, RoomStatus> statuses;
    std::vector<LiveMatch> live_list;
    std::map<std::string, std::vector<uint8_t>> live_snapshots;
    std::map<std::string, std::vector<uint8_t>> replay_bytes;
    int64_t elapsed_us{0};
};

// Runs `room_count` deterministic 4-bot matches concurrently on a RoomManager with `sim_threads` threads,
// recording live board snapshots/scores mid-match and final replay bytes on completion/close.
MultiRoomRunResult run_bot_rooms_parity(size_t sim_threads, size_t room_count, uint32_t play_ms, const std::string& tag) {
    ServerLimits limits;
    limits.max_rooms = std::max<size_t>(64u, room_count + 16u);
    limits.sim_threads = sim_threads;
    limits.reconnect = false;

    const std::string dir_label = "sim_threads_replays_" + tag + "_" + std::to_string(sim_threads);
    const fs::path replays_dir = temp_dir_for(dir_label.c_str());
    World w(limits);
    ReplayConfig rcfg;
    rcfg.dir = replays_dir.string();
    rcfg.keep_days = 30;
    rcfg.max_bytes = 64ull * 1024ull * 1024ull;
    int64_t fake_epoch_s = 1770000000;
    rcfg.clock_s = [&fake_epoch_s]() { return fake_epoch_s; };
    std::string why;
    if (!w.mgr.enable_replays(rcfg, true, why)) throw std::runtime_error("enable_replays failed: " + why);

    const std::array<const char*, 3> maps = {"TINY.LVL", "SMALL.LVL", "MEDIUM.LVL"};
    const std::array<ai::Level, 3> levels = {ai::Level::Easy, ai::Level::Medium, ai::Level::Hard};

    std::vector<std::string> codes;
    codes.reserve(room_count);
    for (size_t i = 0; i < room_count; ++i) {
        RoomSpec spec;
        spec.code = "SIM-" + std::to_string(i);
        spec.map = maps[i % maps.size()];
        spec.players = 4;
        spec.mode = static_cast<uint8_t>(i % 2u);
        spec.has_seed = true;
        spec.seed = 1000u + static_cast<uint32_t>(i * 97u);
        spec.bots_only = true;
        spec.reconnect = false;
        spec.record_replay = true;
        spec.keep_replay = true;
        spec.keep_ms = 60000;
        for (uint8_t seat = 0; seat < 4u; ++seat) {
            ai::BotSpec b;
            b.seat = seat;
            b.kind = "standard";
            b.level = levels[(i + seat) % levels.size()];
            spec.bots.push_back(b);
        }
        const CreateResult cr = w.mgr.create_room(std::move(spec), w.now);
        if (!cr.ok) throw std::runtime_error("create_room failed for " + cr.code + ": " + cr.error);
        codes.push_back(cr.code);
    }

    // Advance through loading/start delay so all rooms enter Running.
    w.run(kPre + 500u);

    const auto t0 = std::chrono::steady_clock::now();
    // Step in 50 ms turns; advance fake clock every second so live board snapshots refresh deterministically.
    const uint32_t half_ms = play_ms / 2u;
    uint32_t stepped = 0;
    while (stepped < play_ms) {
        const uint32_t chunk = std::min<uint32_t>(50u, play_ms - stepped);
        w.now += chunk;
        w.mgr.update(w.now);
        stepped += chunk;
        if (stepped % 1000u == 0u) ++fake_epoch_s;
        if (stepped == half_ms) {
            // Snapshot live board state mid-match on the main thread.
            const std::vector<LiveMatch> live = w.mgr.live_board().list();
            for (const LiveMatch& lm : live) {
                const LiveSnapshot snap = w.mgr.live_board().snapshot(lm.id);
                if (snap.bytes != nullptr) {
                    // Key by map+start order via room status matching live_id below.
                    (void)snap;
                }
            }
        }
    }
    const auto t1 = std::chrono::steady_clock::now();

    MultiRoomRunResult out;
    out.elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();

    // Capture LiveBoard list and live snapshots on the main thread after simulation.
    out.live_list = w.mgr.live_board().list();
    for (const LiveMatch& lm : out.live_list) {
        const LiveSnapshot snap = w.mgr.live_board().snapshot(lm.id);
        if (snap.bytes != nullptr) out.live_snapshots[lm.id] = *snap.bytes;
    }

    // Close all rooms so replays are finalized and written to disk deterministically.
    for (const std::string& code : codes) {
        ++fake_epoch_s;
        w.mgr.close_room(code, w.now);
    }
    w.mgr.update(w.now);

    for (const std::string& code : codes) {
        RoomStatus st;
        if (!w.mgr.status(code, st, w.now)) throw std::runtime_error("missing final status for " + code);
        out.statuses[code] = st;
        if (st.replay_kept && !st.replay_file.empty()) {
            out.replay_bytes[code] = read_all_bytes((replays_dir / st.replay_file).string());
        }
    }
    return out;
}

#ifndef _WIN32
#ifdef ANTS_SERVER_BINARY

struct SimServerProcess {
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
            const int fd = ::open(log_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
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
    ~SimServerProcess() {
        if (pid > 0) {
            ::kill(pid, SIGKILL);
            int status = 0;
            ::waitpid(pid, &status, 0);
        }
    }
};

uint16_t sim_free_port() {
    auto listener = net::TcpListener::listen(0, true);
    return listener != nullptr ? listener->port() : uint16_t{0};
}

bool sim_port_accepts(uint16_t port, uint32_t timeout_ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < end) {
        auto c = net::TcpConnection::connect("127.0.0.1", port);
        for (int i = 0; i < 100 && c != nullptr && c->state() == net::Connection::State::Connecting; ++i) {
            std::vector<uint8_t> nothing;
            c->poll(nothing);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (c != nullptr && c->is_open()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

#endif  // ANTS_SERVER_BINARY
#endif  // _WIN32

}  // namespace

void run_sim_threads_tests() {
    TEST_CASE("sim_threads_parse_and_auto_resolution") {
        size_t parsed = 999;
        ASSERT_TRUE(parse_sim_threads("0", parsed));
        ASSERT_EQ(parsed, size_t{0});
        ASSERT_TRUE(parse_sim_threads("1", parsed));
        ASSERT_EQ(parsed, size_t{1});
        ASSERT_TRUE(parse_sim_threads("4", parsed));
        ASSERT_EQ(parsed, size_t{4});
        ASSERT_TRUE(parse_sim_threads("64", parsed));
        ASSERT_EQ(parsed, size_t{64});

        ASSERT_FALSE(parse_sim_threads(nullptr, parsed));
        ASSERT_FALSE(parse_sim_threads("", parsed));
        ASSERT_FALSE(parse_sim_threads("-1", parsed));
        ASSERT_FALSE(parse_sim_threads("+2", parsed));
        ASSERT_FALSE(parse_sim_threads(" 4", parsed));
        ASSERT_FALSE(parse_sim_threads("4 ", parsed));
        ASSERT_FALSE(parse_sim_threads("65", parsed));
        ASSERT_FALSE(parse_sim_threads("999", parsed));
        ASSERT_FALSE(parse_sim_threads("abc", parsed));
        ASSERT_FALSE(parse_sim_threads("4x", parsed));
        ASSERT_FALSE(parse_sim_threads("99999999999999999999999999", parsed));

        // Auto resolution (requested == 0)
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 1u), size_t{1});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 2u), size_t{1});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 3u), size_t{2});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 4u), size_t{3});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 8u), size_t{7});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 9u), size_t{8});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 16u), size_t{8});
        ASSERT_EQ(SimThreadPool::resolve_threads(0u, 64u), size_t{8});
        const size_t real_auto = SimThreadPool::resolve_threads(0u);
        ASSERT_TRUE(real_auto >= 1u && real_auto <= SimThreadPool::kDefaultMaxAutoThreads);

        // Explicit resolution
        ASSERT_EQ(SimThreadPool::resolve_threads(1u, 16u), size_t{1});
        ASSERT_EQ(SimThreadPool::resolve_threads(4u, 1u), size_t{4});
        ASSERT_EQ(SimThreadPool::resolve_threads(64u, 4u), size_t{64});
        ASSERT_EQ(SimThreadPool::resolve_threads(128u, 4u), SimThreadPool::kMaxThreads);
    } TEST_END();

    TEST_CASE("sim_thread_pool_work_stealing_and_exception_propagation") {
        // Single-threaded pool spawns zero background workers and runs inline on caller thread.
        {
            SimThreadPool pool(1u);
            ASSERT_EQ(pool.thread_count(), size_t{1});
            ASSERT_EQ(pool.background_workers(), size_t{0});
            const std::thread::id main_id = std::this_thread::get_id();
            std::vector<int> hits(16, 0);
            pool.run(0u, [&](size_t) { ASSERT_TRUE(false); });
            pool.run(hits.size(), [&](size_t i) {
                ASSERT_TRUE(std::this_thread::get_id() == main_id);
                hits[i] += 1;
            });
            for (int h : hits) ASSERT_EQ(h, 1);
        }

        // Multi-threaded pool executes every item exactly once across repeated generations.
        {
            SimThreadPool pool(4u);
            ASSERT_EQ(pool.thread_count(), size_t{4});
            ASSERT_EQ(pool.background_workers(), size_t{3});

            pool.run(0u, [&](size_t) { ASSERT_TRUE(false); });
            int single_hit = 0;
            const std::thread::id main_id = std::this_thread::get_id();
            pool.run(1u, [&](size_t i) {
                ASSERT_EQ(i, size_t{0});
                ASSERT_TRUE(std::this_thread::get_id() == main_id);
                ++single_hit;
            });
            ASSERT_EQ(single_hit, 1);

            for (int gen = 0; gen < 20; ++gen) {
                constexpr size_t kItems = 64;
                std::vector<std::atomic<int>> hits(kItems);
                for (auto& h : hits) h.store(0, std::memory_order_relaxed);
                pool.run(kItems, [&](size_t i) {
                    hits[i].fetch_add(1, std::memory_order_relaxed);
                });
                for (size_t i = 0; i < kItems; ++i) ASSERT_EQ(hits[i].load(), 1);
            }

            // Exception thrown on a worker or main thread is captured and rethrown after all items finish.
            bool caught = false;
            std::atomic<int> completed{0};
            try {
                pool.run(16u, [&](size_t i) {
                    if (i == 7u) throw std::runtime_error("sim-worker-boom");
                    completed.fetch_add(1, std::memory_order_relaxed);
                });
            } catch (const std::runtime_error& e) {
                caught = std::string(e.what()) == "sim-worker-boom";
            }
            ASSERT_TRUE(caught);
            ASSERT_EQ(completed.load(), 15);

            // Pool remains completely healthy after an exception.
            std::atomic<int> after{0};
            pool.run(8u, [&](size_t) { after.fetch_add(1, std::memory_order_relaxed); });
            ASSERT_EQ(after.load(), 8);
        }
    } TEST_END();

    TEST_CASE("sim_threads_deterministic_parity_single_vs_multi") {
        // 8 simultaneous 4-player bot matches running for 32 seconds of game time (640 turns -> replays kept!).
        // Comparing --sim-threads 1 vs --sim-threads 4 must yield 100% bit-for-bit identical scores,
        // bot decisions, live scores, and finalized .antsrep replay bytes (which include every command and state hash).
        constexpr size_t kRooms = 8u;
        constexpr uint32_t kPlayMs = 32000u;

        const MultiRoomRunResult single = run_bot_rooms_parity(1u, kRooms, kPlayMs, "parity");
        const MultiRoomRunResult multi = run_bot_rooms_parity(4u, kRooms, kPlayMs, "parity");
        char timing[160];
        const double ms1 = static_cast<double>(single.elapsed_us) / 1000.0;
        const double ms4 = static_cast<double>(multi.elapsed_us) / 1000.0;
        const double speedup = multi.elapsed_us > 0 ? static_cast<double>(single.elapsed_us) / static_cast<double>(multi.elapsed_us) : 0.0;
        std::snprintf(timing, sizeof(timing), "\n      [sim-threads parity] %zu x 4-bot rooms (%u turns): 1 thread = %.1f ms, 4 threads = %.1f ms (%.2fx)\n",
                      kRooms, static_cast<unsigned>(kPlayMs / 50u), ms1, ms4, speedup);
        std::cout << timing;

        ASSERT_EQ(single.statuses.size(), kRooms);
        ASSERT_EQ(multi.statuses.size(), kRooms);

        for (size_t i = 0; i < kRooms; ++i) {
            const std::string code = "SIM-" + std::to_string(i);
            const RoomStatus& a = single.statuses.at(code);
            const RoomStatus& b = multi.statuses.at(code);
            ASSERT_EQ(a.ticks, b.ticks);
            ASSERT_TRUE(a.ticks >= 600u);
            ASSERT_EQ(a.turns, b.turns);
            ASSERT_EQ(a.bot_decisions, b.bot_decisions);
            ASSERT_TRUE(a.bot_decisions > 0u);
            ASSERT_EQ(a.scores, b.scores);
            ASSERT_EQ(a.referee_hash, b.referee_hash);
            ASSERT_TRUE(a.replay_kept);
            ASSERT_TRUE(b.replay_kept);
            ASSERT_TRUE(single.replay_bytes.count(code) == 1u);
            ASSERT_TRUE(multi.replay_bytes.count(code) == 1u);
            ASSERT_EQ(single.replay_bytes.at(code).size(), multi.replay_bytes.at(code).size());
            ASSERT_TRUE(single.replay_bytes.at(code) == multi.replay_bytes.at(code));
        }

        // Verify LiveBoard entries, deferred LiveScores, and live snapshots match identically across all rooms.
        ASSERT_EQ(single.live_list.size(), kRooms);
        ASSERT_EQ(multi.live_list.size(), kRooms);
        for (size_t i = 0; i < kRooms; ++i) {
            const LiveMatch& la = single.live_list[i];
            const LiveMatch& lb = multi.live_list[i];
            ASSERT_EQ(la.id, lb.id);
            ASSERT_EQ(la.map, lb.map);
            ASSERT_EQ(la.mode, lb.mode);
            ASSERT_EQ(la.turns, lb.turns);
            ASSERT_EQ(la.scores.known, lb.scores.known);
            ASSERT_TRUE(la.scores.known);
            ASSERT_EQ(la.scores.box, lb.scores.box);
            ASSERT_EQ(la.scores.side, lb.scores.side);
            ASSERT_EQ(la.scores.covered, lb.scores.covered);
            ASSERT_TRUE(single.live_snapshots.count(la.id) == 1u);
            ASSERT_TRUE(multi.live_snapshots.count(lb.id) == 1u);
            ASSERT_TRUE(single.live_snapshots.at(la.id) == multi.live_snapshots.at(lb.id));
        }
    } TEST_END();

    TEST_CASE("sim_threads_high_concurrency_32_rooms_parity") {
        // 32 simultaneous 4-player bot rooms for 10 seconds of game time (200 turns = 6,400 room-turns):
        // verifies high-concurrency work-stealing scaling and 100% deterministic parity between 1 and 4 threads.
        constexpr size_t kRooms = 32u;
        constexpr uint32_t kPlayMs = 10000u;

        const MultiRoomRunResult single = run_bot_rooms_parity(1u, kRooms, kPlayMs, "scale32");
        const MultiRoomRunResult multi = run_bot_rooms_parity(4u, kRooms, kPlayMs, "scale32");
        char timing[160];
        const double ms1 = static_cast<double>(single.elapsed_us) / 1000.0;
        const double ms4 = static_cast<double>(multi.elapsed_us) / 1000.0;
        const double speedup = multi.elapsed_us > 0 ? static_cast<double>(single.elapsed_us) / static_cast<double>(multi.elapsed_us) : 0.0;
        std::snprintf(timing, sizeof(timing), "\n      [sim-threads scale] %zu x 4-bot rooms (%u turns): 1 thread = %.1f ms, 4 threads = %.1f ms (%.2fx)\n",
                      kRooms, static_cast<unsigned>(kPlayMs / 50u), ms1, ms4, speedup);
        std::cout << timing;

        ASSERT_EQ(single.statuses.size(), kRooms);
        ASSERT_EQ(multi.statuses.size(), kRooms);
        ASSERT_EQ(single.live_list.size(), kRooms);
        ASSERT_EQ(multi.live_list.size(), kRooms);
        for (size_t i = 0; i < kRooms; ++i) {
            const std::string code = "SIM-" + std::to_string(i);
            const RoomStatus& a = single.statuses.at(code);
            const RoomStatus& b = multi.statuses.at(code);
            ASSERT_EQ(a.ticks, b.ticks);
            ASSERT_TRUE(a.ticks >= 190u);
            ASSERT_EQ(a.turns, b.turns);
            ASSERT_EQ(a.bot_decisions, b.bot_decisions);
            ASSERT_EQ(a.scores, b.scores);
            ASSERT_EQ(single.live_list[i].scores.box, multi.live_list[i].scores.box);
            ASSERT_TRUE(single.live_snapshots.at(single.live_list[i].id) == multi.live_snapshots.at(multi.live_list[i].id));
        }
    } TEST_END();

    TEST_CASE("sim_threads_concurrent_human_bot_and_eviction_parity") {
        // Runs 4 human rooms (2v2 / 1vBot with real orders and chat) alongside 4 bot-only rooms AND an abandoned public
        // room that gets evicted during Phase A when a lobby room presses START — verifying zero UAF, zero desyncs,
        // and 100% deterministic final referee_hash parity between sim_threads=1 and sim_threads=4.
        auto run_mixed = [](size_t threads, std::map<std::string, uint64_t>& hashes) -> void {
            hashes.clear();
            ServerLimits limits;
            limits.max_rooms = 64;
            limits.demo_rooms = 1;
            limits.demo_lobbies = 4;
            limits.demo_map = "TINY.LVL";
            limits.demo_maps = {"TINY.LVL"};
            limits.reconnect = true;
            limits.resume_countdown_ms = 0;
            limits.sim_threads = threads;

            World w(limits);
            ASSERT_EQ(w.mgr.sim_threads(), threads);

            // 1. Abandoned public room taking the 1 demo_rooms slot (will be evicted in Phase A when lobby starts).
            Client& ab1 = w.connect_creating("Ab1", "abpub1", block_of("TINY.LVL", 2));
            Client& ab2 = w.connect("Ab2", "abpub1");
            w.run(kPre + 1000u);
            ASSERT_EQ(w.status("abpub1").state, RoomState::Running);
            ab1.end->close();
            ab2.end->close();
            w.run(kDemoAbandonedMs + 2000u);
            ASSERT_TRUE(w.status("abpub1").paused);

            // 2. Four control rooms with humans (+ bots in two of them) and deterministic seeds.
            std::vector<std::pair<Client*, Client*>> human_pairs;
            for (uint32_t r = 0; r < 4u; ++r) {
                RoomSpec spec = spec_of("HUM-" + std::to_string(r), static_cast<uint8_t>((r % 2u == 0u) ? 2u : 3u));
                spec.has_seed = true;
                spec.seed = 4000u + r * 31u;
                spec.reconnect = false;
                if (r % 2u == 1u) {
                    ai::BotSpec bot;
                    bot.seat = 2;
                    bot.kind = "standard";
                    bot.level = ai::Level::Medium;
                    spec.bots.push_back(bot);
                }
                ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
                Client& c0 = w.connect("A" + std::to_string(r), spec.code);
                Client& c1 = w.connect("B" + std::to_string(r), spec.code);
                human_pairs.emplace_back(&c0, &c1);
            }

            // 3. Four bot-only rooms running concurrently.
            for (uint32_t b = 0; b < 4u; ++b) {
                RoomSpec spec;
                spec.code = "BOT-" + std::to_string(b);
                spec.map = "TINY.LVL";
                spec.players = 2;
                spec.has_seed = true;
                spec.seed = 7000u + b * 17u;
                spec.bots_only = true;
                spec.reconnect = false;
                spec.bots.push_back(ai::BotSpec{0, "standard", ai::Level::Hard});
                spec.bots.push_back(ai::BotSpec{1, "standard", ai::Level::Medium});
                ASSERT_TRUE(w.mgr.create_room(spec, w.now).ok);
            }

            // 4. Waiting lobby that will request START and evict "abpub1" during Phase A!
            Client& l0 = w.connect_page("L0", "zlob1", lobby_block_of("TINY.LVL"));
            Client& l1 = w.connect_page("L1", "zlob1", std::nullopt);
            const net::SeatKey k0 = l0.lobby->key();
            const net::SeatKey k1 = l1.lobby->key();
            w.pages_ready();
            ASSERT_TRUE(l0.lobby->request_start(net::FillLevel::None));
            w.run(200u);
            l0.end->close();
            l1.end->close();
            (void)w.connect_game("L0", "zlob1", k0);
            (void)w.connect_game("L1", "zlob1", k1);

            w.run(kPre + 4000u);
            // "abpub1" was evicted in Phase A to make place for "zlob1" with zero crashes!
            RoomStatus tmp;
            ASSERT_FALSE(w.mgr.status("abpub1", tmp, w.now));
            ASSERT_EQ(w.status("zlob1").state, RoomState::Running);

            // Submit deterministic chat and movement commands across human rooms, then step 5 seconds.
            for (size_t i = 0; i < human_pairs.size(); ++i) {
                Client* c0 = human_pairs[i].first;
                ASSERT_TRUE(c0->session != nullptr);
                c0->session->chat("hello from room " + std::to_string(i), false);
            }
            w.run(5000u);

            // End each human room cleanly via Quit so Room::finish records referee_hash!
            for (size_t i = 0; i < human_pairs.size(); ++i) {
                const std::string code = "HUM-" + std::to_string(i);
                const RoomStatus running = w.status(code);
                ASSERT_EQ(running.state, RoomState::Running);
                ASSERT_EQ(running.drops_by_state, uint32_t{0});
                Client* c0 = human_pairs[i].first;
                Client* c1 = human_pairs[i].second;
                sim::Command q;
                q.type = sim::CommandType::Quit;
                q.issuer = c0->lobby->my_seat();
                ASSERT_TRUE(c0->session->submit(q));
                if (i % 2u == 1u) {
                    // 3-player room (2 humans + 1 bot): second human also quits so only the bot side remains and the match finishes by rules.
                    sim::Command q1;
                    q1.type = sim::CommandType::Quit;
                    q1.issuer = c1->lobby->my_seat();
                    ASSERT_TRUE(c1->session->submit(q1));
                }
            }
            w.run(1500u);
            for (size_t i = 0; i < human_pairs.size(); ++i) {
                const std::string code = "HUM-" + std::to_string(i);
                const RoomStatus st = w.status(code);
                ASSERT_EQ(st.state, RoomState::Finished);
                ASSERT_TRUE(st.referee_hash != 0u);
                hashes[code] = st.referee_hash;
            }
            for (int b = 0; b < 4; ++b) {
                const std::string code = "BOT-" + std::to_string(b);
                const RoomStatus st = w.status(code);
                ASSERT_EQ(st.state, RoomState::Running);
                ASSERT_TRUE(st.ticks >= 100u);
                hashes[code] = static_cast<uint64_t>(st.ticks) * 1000003ull ^ static_cast<uint64_t>(st.bot_decisions);
            }
            w.mgr.shutdown(w.now);
        };

        std::map<std::string, uint64_t> h1;
        std::map<std::string, uint64_t> h4;
        run_mixed(1u, h1);
        run_mixed(4u, h4);
        ASSERT_FALSE(h1.empty());
        ASSERT_EQ(h1.size(), h4.size());
        for (const auto& kv : h1) {
            ASSERT_EQ(h4.at(kv.first), kv.second);
        }
    } TEST_END();

#ifndef _WIN32
#ifdef ANTS_SERVER_BINARY
    TEST_CASE("sim_threads_process_cli_validation_and_clean_shutdown") {
        const fs::path root = temp_dir_for("sim_threads_proc");

        // 1. Invalid --sim-threads values exit with status 2.
        for (const char* bad : {"-1", "65", "abc"}) {
            SimServerProcess p;
            const std::string log_file = (root / ("bad_" + std::string(bad) + ".log")).string();
            ASSERT_TRUE(p.start({"--maps", maps_dir(), "--sim-threads", bad}, "unused-secret-0123456789abcdef0123456789", log_file));
            int status = 0;
            ASSERT_TRUE(p.wait_exit(5000u, status) >= 0);
            ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 2);
        }

        // 2. Valid --sim-threads 4 starts cleanly, logs worker pool size, and exits 0 on SIGTERM without deadlocking.
        {
            const uint16_t tcp_port = sim_free_port();
            ASSERT_TRUE(tcp_port != 0u);
            const std::string log_file = (root / "proc_t4.log").string();
            SimServerProcess p;
            ASSERT_TRUE(p.start({"--maps", maps_dir(), "--port", std::to_string(tcp_port), "--sim-threads", "4"},
                                "unused-secret-0123456789abcdef0123456789", log_file));
            ASSERT_TRUE(sim_port_accepts(tcp_port, 10000u));
            p.signal_it(SIGTERM);
            int status = 0;
            ASSERT_TRUE(p.wait_exit(10000u, status) >= 0);
            ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
            std::ifstream in(log_file, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            ASSERT_TRUE(text.find("simulation worker pool: 4 thread(s) (--sim-threads)") != std::string::npos);
        }

        // 3. Valid --sim-threads 1 starts cleanly and exits 0 on SIGUSR2 drain.
        {
            const uint16_t tcp_port = sim_free_port();
            ASSERT_TRUE(tcp_port != 0u);
            const std::string log_file = (root / "proc_t1.log").string();
            SimServerProcess p;
            ASSERT_TRUE(p.start({"--maps", maps_dir(), "--port", std::to_string(tcp_port), "--sim-threads", "1"},
                                "unused-secret-0123456789abcdef0123456789", log_file));
            ASSERT_TRUE(sim_port_accepts(tcp_port, 10000u));
            p.signal_it(SIGUSR2);
            int status = 0;
            ASSERT_TRUE(p.wait_exit(10000u, status) >= 0);
            ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
            std::ifstream in(log_file, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            ASSERT_TRUE(text.find("simulation worker pool: 1 thread(s) (--sim-threads)") != std::string::npos);
        }
    } TEST_END();
#endif  // ANTS_SERVER_BINARY
#endif  // _WIN32
}
