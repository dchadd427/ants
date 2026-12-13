// ants_load: a load test of the game server. It plays many matches at once against a running ants_server, each player a real client over a real connection (the lobby, the
// lock-step session and an engine of its own, as the game runs them), and reports how well the server keeps the turn: a match runs 20 ticks a second, and a server that
// cannot finish a pass of its loop within a turn holds back every match at once. The numbers it gives and how to read them: docs/LOADTEST.md.
//
// Usage:
//   ants_load [--server tcp://HOST:PORT | wss://HOST/ws] [--rooms N] [--people P] [--fill none|easy|medium|hard] [--map NAME] [--minutes M] [--ramp-seconds S]
//             [--orders-per-minute K] [--maps DIR] [--report-every S] [--quiet]
//   ants_load --selftest --server-binary PATH
//
// The server must be one of a test (never the live site): started with demo rooms (each room of this tool is a demo room, made by its first player's Hello), with enough of
// them (--demo-rooms, at most 255), and with --no-address-limits, because every client comes from this one machine. --start-countdown-seconds 0 keeps the numbers clean.
#include "ants_assets/lvl_parser.hpp"
#include "ants_net/address.hpp"
#include "ants_net/lobby.hpp"
#include "ants_net/netgame.hpp"
#include "ants_net/protocol.hpp"
#include "ants_net/session.hpp"
#include "ants_net/tcp.hpp"
#include "ants_net/tls.hpp"
#include "ants_net/wss.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace ants;

struct Options {
    std::string server{"tcp://127.0.0.1:4001"};
    int rooms{10};
    int people{2};
    net::FillLevel fill{net::FillLevel::Medium};
    std::string map{"TREASURE.LVL"};
    double minutes{5.0};
    int ramp_seconds{30};
    int orders_per_minute{40};
    std::string maps_dir;
    int report_every{10};
    bool quiet{false};
    bool selftest{false};
    std::string server_binary;
};

uint32_t now_ms() {
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now();
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}

// Where the clients connect: a plain TCP game port (a test server on this machine or a private network) or the site's encrypted WebSocket door (a staging copy behind its nginx)
struct Target {
    bool tcp{true};
    std::string host;
    uint16_t port{4001};
    net::WssUrl url;
};

bool parse_target(const std::string& text, Target& out, std::string& why) {
    const std::string tcp_prefix = "tcp://";
    if (text.rfind(tcp_prefix, 0) == 0) {
        const std::string rest = text.substr(tcp_prefix.size());
        const size_t colon = rest.rfind(':');
        if (colon == std::string::npos || colon == 0) { why = "tcp://HOST:PORT expected"; return false; }
        const long port = std::strtol(rest.c_str() + colon + 1, nullptr, 10);
        if (port < 1 || port > 65535) { why = "bad port"; return false; }
        out.tcp = true;
        out.host = rest.substr(0, colon);
        out.port = static_cast<uint16_t>(port);
        return true;
    }
    out.tcp = false;
    return net::parse_wss_url(text, out.url, why);
}

std::unique_ptr<net::Connection> open_link(const Target& t, std::string& why) {
    if (t.tcp) {
        auto c = net::TcpConnection::connect(t.host, t.port);
        if (!c) why = "the address cannot be used";
        return c;
    }
    net::TlsTrust trust;
    return net::WssConnection::connect(t.url, t.url.host, trust, why);
}

// One player: a lobby that joins (or, for the first player, makes) the room, then a session that plays the match with an engine of its own, giving orders at a person's pace
struct Player {
    std::unique_ptr<net::Connection> link;
    std::unique_ptr<net::ClientLobby> lobby;
    sim::SimulationEngine sim;
    std::unique_ptr<net::ClientSession> session;
    uint32_t rng{1};
    uint32_t next_order_ms{0};
    uint32_t map_w{40};
    uint32_t map_h{40};
    bool failed{false};
    std::string why;

    uint32_t next_random() {
        rng = rng * 1664525u + 1013904223u;
        return rng >> 8;
    }
};

enum class RoomPhase : uint8_t { Joining, Starting, Playing, Done, Failed };

// The turn as one room's players see it: the ticks their engines ran, and the longest wait between two ticks once the match began (a pause of the server's loop shows here)
struct RoomClock {
    uint64_t last_tick{0};
    uint32_t last_change_ms{0};
    uint32_t worst_gap_ms{0};
    uint32_t stalls{0};                 // waits of more than 250 ms between two ticks (five turns)
    uint64_t ticks_at_sample{0};
    uint32_t sample_ms{0};
};

struct Room {
    std::string code;
    RoomPhase phase{RoomPhase::Joining};
    std::vector<std::unique_ptr<Player>> players;
    uint32_t began_ms{0};
    uint32_t start_asked_ms{0};
    RoomClock clock;
    std::string why;
};

// A demo room's code: six lower-case letters and digits, from the room's number and this run's salt (several ants_load processes against one server must not meet in a room)
std::string room_code(uint32_t n, uint32_t salt) {
    static const char kChars[] = "abcdefghjkmnpqrstuvwxyz23456789";
    std::string code;
    uint32_t v = n * 2654435761u + salt;
    for (int i = 0; i < 6; ++i) {
        code.push_back(kChars[v % static_cast<uint32_t>(sizeof(kChars) - 1)]);
        v = v / static_cast<uint32_t>(sizeof(kChars) - 1) + n * 7919u + static_cast<uint32_t>(i) * 104729u;
    }
    return code;
}

class LoadTest {
public:
    LoadTest(Options o, Target t) : o_(std::move(o)), t_(std::move(t)) {}

    // Plays until the time is up; 0 when every room began its match and kept the turn, 1 when one failed, never began, or the server held the turn back for long
    int run() {
        const uint32_t end_ms = now_ms() + static_cast<uint32_t>(o_.minutes * 60000.0);
        uint32_t next_report = now_ms() + static_cast<uint32_t>(o_.report_every) * 1000u;
        uint32_t worst_pass = 0;
        while (now_ms() < end_ms) {
            const uint32_t pass_start = now_ms();
            open_rooms(pass_start);
            for (Room& r : rooms_) update_room(r, pass_start);
            const uint32_t pass = now_ms() - pass_start;
            worst_pass = std::max(worst_pass, pass);
            if (now_ms() >= next_report) {
                report(worst_pass);
                worst_pass = 0;
                next_report += static_cast<uint32_t>(o_.report_every) * 1000u;
            }
            if (failures_ >= 10u * static_cast<uint32_t>(o_.rooms) && matches_begun_ == 0) {
                std::fprintf(stderr, "ants_load: %u rooms failed and none began: giving up\n", failures_);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        // a room that is still joining or starting at the end, or that began and never ticked, did not play: the test must not pass on it
        for (Room& r : rooms_) {
            if (r.phase == RoomPhase::Joining || r.phase == RoomPhase::Starting) fail(r, "the match had not begun when the test ended");
            else if (r.phase == RoomPhase::Playing && r.clock.last_tick == 0) fail(r, "the match began and never ticked");
        }
        return summary();
    }

private:
    Options o_;
    Target t_;
    std::vector<Room> rooms_;
    uint32_t started_ms_{now_ms()};
    uint32_t salt_{static_cast<uint32_t>(std::random_device{}())};
    uint32_t made_{0};
    uint32_t matches_done_{0};
    uint32_t matches_begun_{0};
    uint32_t next_open_ms_{0};          // after a room failed, no new room before this (an unreachable server is not asked every pass)
    uint32_t failures_{0};
    uint32_t total_stalls_{0};
    uint32_t worst_gap_ever_{0};

    // Opens rooms along the ramp: room i is begun at i * ramp / rooms seconds, and a room whose match ended is replaced, so that the number that play stays at --rooms
    void open_rooms(uint32_t now) {
        const uint32_t elapsed = now - started_ms_;
        const uint32_t ramp_ms = static_cast<uint32_t>(o_.ramp_seconds) * 1000u;
        const uint32_t due = ramp_ms == 0 ? static_cast<uint32_t>(o_.rooms) : std::min<uint32_t>(static_cast<uint32_t>(o_.rooms), elapsed * static_cast<uint32_t>(o_.rooms) / ramp_ms + 1);
        uint32_t live = 0;
        for (const Room& r : rooms_) {
            if (r.phase != RoomPhase::Done && r.phase != RoomPhase::Failed) ++live;
        }
        rooms_.erase(std::remove_if(rooms_.begin(), rooms_.end(), [](const Room& r) { return r.phase == RoomPhase::Done || r.phase == RoomPhase::Failed; }), rooms_.end());
        const uint32_t wanted = std::min<uint32_t>(due, static_cast<uint32_t>(o_.rooms));
        while (live < wanted && static_cast<int32_t>(now - next_open_ms_) >= 0) {
            begin_room(now);
            ++live;
        }
    }

    void begin_room(uint32_t now) {
        Room r;
        r.code = room_code(++made_, salt_);
        net::CreateBlock block;
        block.map_name = o_.map;
        block.seats = static_cast<uint8_t>(o_.fill == net::FillLevel::None ? o_.people : 4);
        block.flags = net::kCreateLeaderStarts;
        for (int p = 0; p < o_.people; ++p) {
            auto pl = std::make_unique<Player>();
            pl->rng = made_ * 31u + static_cast<uint32_t>(p) * 7u + 1u;
            pl->link = open_link(t_, pl->why);
            if (!pl->link) {
                r.phase = RoomPhase::Failed;
                r.why = "connect: " + pl->why;
                break;
            }
            net::ClientLobby::Config cc;
            cc.name = "Load " + std::to_string(p + 1);
            cc.room = r.code;
            cc.platform = 0;
            if (p == 0) cc.create = block;
            pl->lobby = std::make_unique<net::ClientLobby>(pl->link.get(), cc);
            r.players.push_back(std::move(pl));
        }
        r.start_asked_ms = now;
        if (r.phase == RoomPhase::Failed) note_failure(r);
        rooms_.push_back(std::move(r));
    }

    void note_failure(Room& r) {
        ++failures_;
        next_open_ms_ = now_ms() + 1000;
        if (!o_.quiet) std::fprintf(stderr, "ants_load: room %s failed: %s\n", r.code.c_str(), r.why.c_str());
    }

    void fail(Room& r, const std::string& why) {
        if (r.phase == RoomPhase::Failed || r.phase == RoomPhase::Done) return;
        r.phase = RoomPhase::Failed;
        r.why = why;
        note_failure(r);
        for (auto& p : r.players) {
            if (p->link) p->link->close();
        }
    }

    void update_room(Room& r, uint32_t now) {
        if (r.phase == RoomPhase::Done || r.phase == RoomPhase::Failed) return;
        // the players after the first join once the first has made the room (its Welcome came): a Hello for a code that does not exist yet makes nothing without a block
        const bool made = r.players.front()->lobby->phase() == net::ClientLobby::Phase::InRoom || r.players.front()->lobby->phase() >= net::ClientLobby::Phase::Loading;
        for (size_t i = 0; i < r.players.size(); ++i) {
            Player& p = *r.players[i];
            if (i > 0 && !made && p.lobby->phase() == net::ClientLobby::Phase::Connecting) continue;
            update_player(r, p, now);
            if (r.phase == RoomPhase::Failed) return;
        }
        if (r.phase == RoomPhase::Joining) {
            Player& lead = *r.players.front();
            int people = 0;
            for (const auto& s : lead.lobby->room().slots) {
                if (s.state == net::SlotState::Client) ++people;
            }
            if (people == o_.people && lead.lobby->is_leader()) {
                std::array<net::FillLevel, sim::MAX_PLAYERS> fill{};
                fill.fill(o_.fill);
                if (lead.lobby->request_start(fill)) {
                    r.phase = RoomPhase::Starting;
                    r.start_asked_ms = now;
                }
            } else if (now - r.start_asked_ms > 60000) {
                fail(r, "the room did not fill within a minute");
            }
        } else if (r.phase == RoomPhase::Starting && now - r.start_asked_ms > 120000) {
            fail(r, "the match did not begin within two minutes of START");
        }
        if (r.phase == RoomPhase::Starting || r.phase == RoomPhase::Playing) {
            bool all_begun = true;
            bool all_over = true;
            for (const auto& p : r.players) {
                if (!p->session) all_begun = false;
                if (!p->session || !p->sim.is_match_over()) all_over = false;
            }
            if (all_begun && r.phase == RoomPhase::Starting) {
                r.phase = RoomPhase::Playing;
                ++matches_begun_;
                r.began_ms = now;
                r.clock = RoomClock{};
            }
            if (r.phase == RoomPhase::Playing) {
                watch_clock(r, now);
                if (r.clock.last_tick == 0 && now - r.began_ms > 90000) {            // (the start countdown holds the first tick up to 60 s)
                    fail(r, "the match began and did not tick for 90 seconds");
                    return;
                }
                if (all_over) {
                    r.phase = RoomPhase::Done;
                    ++matches_done_;
                    for (auto& p : r.players) p->link->close();
                }
            }
        }
    }

    // The ticks of the room's first player: a match runs 20 a second once its first tick came (the countdown before it is the server's rule, not a delay)
    void watch_clock(Room& r, uint32_t now) {
        const uint64_t tick = r.players.front()->sim.current_tick();
        RoomClock& c = r.clock;
        if (tick == 0) return;
        if (c.last_tick == 0) {
            c.last_tick = tick;
            c.last_change_ms = now;
            c.ticks_at_sample = tick;
            c.sample_ms = now;
            return;
        }
        if (tick != c.last_tick) {
            const uint32_t gap = now - c.last_change_ms;
            if (gap > 250) {
                ++c.stalls;
                ++total_stalls_;
            }
            c.worst_gap_ms = std::max(c.worst_gap_ms, gap);
            worst_gap_ever_ = std::max(worst_gap_ever_, gap);
            c.last_tick = tick;
            c.last_change_ms = now;
        }
    }

    void update_player(Room& r, Player& p, uint32_t now) {
        if (p.link->state() == net::Connection::State::Failed) {
            fail(r, "the link failed");
            return;
        }
        p.lobby->update(now);
        (void)p.lobby->take_chat();
        for (const net::ClientLobby::Event& ev : p.lobby->take_events()) {
            if (ev.type == net::ClientLobby::Event::Type::Rejected || ev.type == net::ClientLobby::Event::Type::Disconnected) {
                fail(r, ev.type == net::ClientLobby::Event::Type::Rejected ? "the server refused a player (is --demo-rooms large enough, and --no-address-limits set?)" : "a player's link closed");
                return;
            }
            if (ev.type == net::ClientLobby::Event::Type::StartRequested) {
                const net::StartMsg& s = p.lobby->start_info();
                const std::string path = o_.maps_dir + "/" + s.map_name;
                assets::LevelData level;
                uint64_t hash = 0;
                const bool ok = level.load_from_file(path, nullptr) && net::hash_file(path, hash) && hash == s.map_hash;
                if (ok) {
                    p.sim.set_fog_of_war_enabled(s.fog);
                    p.sim.set_game_mode(s.game_mode());
                    p.sim.init(level, s.seed, s.roster);
                    sim::apply_start_teams(p.sim, s.teams());
                    p.map_w = level.width();
                    p.map_h = level.height();
                }
                p.lobby->report_loaded(ok);
                if (!ok) {
                    fail(r, "the map " + s.map_name + " is not in " + o_.maps_dir + " or differs from the server's");
                    return;
                }
            } else if (ev.type == net::ClientLobby::Event::Type::Begun) {
                net::ClientSession::Config sc;
                sc.player = p.lobby->my_seat();
                sc.host = net::kNoSeat;
                sc.migration = false;
                p.session = std::make_unique<net::ClientSession>(p.sim, sc);
                p.session->set_connection(p.link.get());
                p.session->start(now);
                p.next_order_ms = now + 1000;
            }
        }
        if (!p.session) return;
        p.session->update(now);
        if (p.sim.is_match_over()) p.session->finish();
        if (p.session->lost()) {
            if (!p.sim.is_match_over()) fail(r, "a player lost the match's link");
            return;
        }
        if (o_.orders_per_minute > 0 && now >= p.next_order_ms && p.session->mode() == net::ClientSession::Mode::Normal) {
            p.next_order_ms = now + 60000u / static_cast<uint32_t>(o_.orders_per_minute);
            std::vector<uint32_t> mine;
            for (const auto& a : p.sim.get_world_state().ants) {
                if (a.player_id == p.session->player()) mine.push_back(a.id);
            }
            if (!mine.empty()) {
                sim::Command c;
                c.type = (p.next_random() % 4 == 0) ? sim::CommandType::Hatch : sim::CommandType::GroupMove;
                if (c.type == sim::CommandType::GroupMove) {
                    c.tile_x = static_cast<int16_t>(p.next_random() % p.map_w);
                    c.tile_y = static_cast<int16_t>(p.next_random() % p.map_h);
                    for (size_t i = 0; i < mine.size() && i < 6; ++i) c.ants.push_back(mine[(i + p.next_random()) % mine.size()]);
                }
                p.session->submit(c);
            }
        }
    }

    void report(uint32_t worst_pass) {
        int joining = 0, playing = 0;
        uint32_t worst_gap = 0;
        double min_rate = 1e9, sum_rate = 0;
        int rated = 0;
        const uint32_t now = now_ms();
        for (Room& r : rooms_) {
            if (r.phase == RoomPhase::Joining || r.phase == RoomPhase::Starting) ++joining;
            if (r.phase != RoomPhase::Playing) continue;
            ++playing;
            RoomClock& c = r.clock;
            worst_gap = std::max(worst_gap, c.worst_gap_ms);
            if (c.sample_ms != 0 && now > c.sample_ms + 1000) {
                const double rate = static_cast<double>(c.last_tick - c.ticks_at_sample) * 1000.0 / static_cast<double>(now - c.sample_ms);
                min_rate = std::min(min_rate, rate);
                sum_rate += rate;
                ++rated;
            }
            c.ticks_at_sample = c.last_tick;
            c.sample_ms = now;
            c.worst_gap_ms = 0;
        }
        std::printf("t=%4us  rooms: %3d playing, %3d joining | ticks/s: avg %5.1f, min %5.1f (20 is on time) | worst wait for a tick %4u ms | stalls >250 ms: %u | matches ended: %u | failed: %u | this tool's slowest pass %u ms\n",
                    (now - started_ms_) / 1000u, playing, joining, rated ? sum_rate / rated : 0.0, rated ? min_rate : 0.0, worst_gap, total_stalls_, matches_done_, failures_, worst_pass);
        std::fflush(stdout);
    }

    int summary() const {
        std::printf("ants_load: %u rooms made, %u matches ended, %u failed, %u stalls over 250 ms, the longest wait for a tick %u ms\n", made_, matches_done_, failures_, total_stalls_, worst_gap_ever_);
        return (failures_ == 0 && worst_gap_ever_ < 1000) ? 0 : 1;
    }
};

void print_usage(std::FILE* to) {
    std::fprintf(to,
        "Usage: ants_load [--server tcp://HOST:PORT | wss://HOST/ws] [--rooms N] [--people P] [--fill none|easy|medium|hard] [--map NAME] [--minutes M]\n"
        "                 [--ramp-seconds S] [--orders-per-minute K] [--maps DIR] [--report-every S] [--quiet]\n"
        "       ants_load --selftest --server-binary PATH\n"
        "Plays many matches at once against a TEST game server and reports whether it keeps the turn (docs/LOADTEST.md).\n"
        "  --server          tcp://HOST:PORT (default tcp://127.0.0.1:4001) or wss://HOST/ws\n"
        "  --rooms N         matches that play at the same time (default 10; 1 to 2000); a match that ends is replaced\n"
        "  --people P        players of each match (1 to 4, default 2)\n"
        "  --fill LEVEL      the bots that take the other seats of four (default medium; none: the match has the people only)\n"
        "  --map NAME        the map of every match (default TREASURE.LVL; the server must list it in --demo-maps)\n"
        "  --minutes M       how long the test runs (default 5)\n"
        "  --ramp-seconds S  the rooms are begun evenly over this time (default 30)\n"
        "  --orders-per-minute K  orders of each player (default 40; 0: none)\n"
        "  --maps DIR        where this machine reads the maps (default: the original game's maps of this checkout)\n"
        "  --report-every S  a line every S seconds (default 10)\n");
}

bool parse_int(const char* text, int lo, int hi, int& out) {
    char* end = nullptr;
    const long v = std::strtol(text, &end, 10);
    if (end == text || *end != '\0' || v < lo || v > hi) return false;
    out = static_cast<int>(v);
    return true;
}

int parse_options(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs a value\n", name);
                return nullptr;
            }
            return argv[++i];
        };
        const char* v = nullptr;
        if (a == "--help" || a == "-h") {
            print_usage(stdout);
            return 0;
        } else if (a == "--selftest") {
            o.selftest = true;
        } else if (a == "--quiet") {
            o.quiet = true;
        } else if (a == "--server") {
            if ((v = value("--server")) == nullptr) return 2;
            o.server = v;
        } else if (a == "--server-binary") {
            if ((v = value("--server-binary")) == nullptr) return 2;
            o.server_binary = v;
        } else if (a == "--map") {
            if ((v = value("--map")) == nullptr) return 2;
            o.map = v;
        } else if (a == "--maps") {
            if ((v = value("--maps")) == nullptr) return 2;
            o.maps_dir = v;
        } else if (a == "--rooms") {
            if ((v = value("--rooms")) == nullptr || !parse_int(v, 1, 2000, o.rooms)) { std::fprintf(stderr, "--rooms takes 1 to 2000\n"); return 2; }
        } else if (a == "--people") {
            if ((v = value("--people")) == nullptr || !parse_int(v, 1, 4, o.people)) { std::fprintf(stderr, "--people takes 1 to 4\n"); return 2; }
        } else if (a == "--ramp-seconds") {
            if ((v = value("--ramp-seconds")) == nullptr || !parse_int(v, 0, 3600, o.ramp_seconds)) { std::fprintf(stderr, "--ramp-seconds takes 0 to 3600\n"); return 2; }
        } else if (a == "--orders-per-minute") {
            if ((v = value("--orders-per-minute")) == nullptr || !parse_int(v, 0, 600, o.orders_per_minute)) { std::fprintf(stderr, "--orders-per-minute takes 0 to 600\n"); return 2; }
        } else if (a == "--report-every") {
            if ((v = value("--report-every")) == nullptr || !parse_int(v, 1, 3600, o.report_every)) { std::fprintf(stderr, "--report-every takes 1 to 3600\n"); return 2; }
        } else if (a == "--minutes") {
            if ((v = value("--minutes")) == nullptr) return 2;
            char* end = nullptr;
            o.minutes = std::strtod(v, &end);
            if (end == v || *end != '\0' || !(o.minutes > 0.0) || o.minutes > 1440.0) { std::fprintf(stderr, "--minutes takes more than 0 and at most 1440\n"); return 2; }
        } else if (a == "--fill") {
            if ((v = value("--fill")) == nullptr) return 2;
            const std::string f = v;
            if (f == "none") o.fill = net::FillLevel::None;
            else if (f == "easy") o.fill = net::FillLevel::Easy;
            else if (f == "medium") o.fill = net::FillLevel::Medium;
            else if (f == "hard") o.fill = net::FillLevel::Hard;
            else { std::fprintf(stderr, "--fill takes none, easy, medium or hard\n"); return 2; }
        } else {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            print_usage(stderr);
            return 2;
        }
    }
    if (o.fill == net::FillLevel::None && o.people < 2) {
        std::fprintf(stderr, "a match needs two players: --people 2 or more, or bots with --fill\n");
        return 2;
    }
    if (o.maps_dir.empty()) o.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
    return -1;
}

#ifndef _WIN32
// The self-test: a real ants_server on a free port of this machine, two rooms of two people and medium bots on TINY.LVL for twenty seconds; every room must begin its match and keep the turn
uint16_t free_port() {
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    socklen_t len = sizeof(a);
    uint16_t port = 0;
    if (s >= 0 && ::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 && ::getsockname(s, reinterpret_cast<sockaddr*>(&a), &len) == 0) port = ntohs(a.sin_port);
    if (s >= 0) ::close(s);
    return port;
}

int selftest(const Options& base) {
    if (base.server_binary.empty()) {
        std::fprintf(stderr, "--selftest needs --server-binary PATH (the ants_server of this build)\n");
        return 2;
    }
    const uint16_t port = free_port();
    if (port == 0) {
        std::fprintf(stderr, "selftest: no free port\n");
        return 1;
    }
    const std::string maps = base.maps_dir;
    const std::string port_text = std::to_string(port);
    const pid_t child = ::fork();
    if (child == 0) {
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
        }
        ::execl(base.server_binary.c_str(), base.server_binary.c_str(), "--maps", maps.c_str(), "--port", port_text.c_str(), "--demo-rooms", "8", "--demo-map", "TINY.LVL",
                "--demo-lobbies", "0", "--no-address-limits", "--start-countdown-seconds", "0", "--no-reconnect", static_cast<char*>(nullptr));
        std::_Exit(127);
    }
    if (child < 0) {
        std::fprintf(stderr, "selftest: cannot start the server\n");
        return 1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    Options o = base;
    o.server = "tcp://127.0.0.1:" + port_text;
    o.rooms = 2;
    o.people = 2;
    o.fill = net::FillLevel::Medium;
    o.map = "TINY.LVL";
    o.minutes = 20.0 / 60.0;
    o.ramp_seconds = 1;
    o.report_every = 10;
    Target t;
    std::string why;
    parse_target(o.server, t, why);
    LoadTest test(o, t);
    const int rc = test.run();
    ::kill(child, SIGTERM);
    int status = 0;
    ::waitpid(child, &status, 0);
    std::printf("ants_load selftest: %s\n", rc == 0 ? "passed" : "FAILED");
    return rc;
}
#endif

}  // namespace

int main(int argc, char** argv) {
    Options o;
    const int parsed = parse_options(argc, argv, o);
    if (parsed >= 0) return parsed;
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
    if (o.selftest) return selftest(o);
#else
    if (o.selftest) {
        std::fprintf(stderr, "the self-test needs a POSIX system\n");
        return 2;
    }
#endif
    Target t;
    std::string why;
    if (!parse_target(o.server, t, why)) {
        std::fprintf(stderr, "--server: %s\n", why.c_str());
        return 2;
    }
    std::printf("ants_load: %d rooms of %d people%s on %s against %s for %.1f minutes\n", o.rooms, o.people, o.fill == net::FillLevel::None ? "" : " and bots", o.map.c_str(), o.server.c_str(), o.minutes);
    LoadTest test(o, t);
    return test.run();
}
