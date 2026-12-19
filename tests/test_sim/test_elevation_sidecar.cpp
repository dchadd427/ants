// Issue #416: the engine reads the Map Maker's elevation sidecar (<map>.elev.json) next to a custom map, and a map without one stays 100 % flat (#405).
// The fixture tests/data/elevation_sidecar/mm_fixture.elev.json is a real file made by web/front/mapmaker_elevation.js (tests/scripts/gen_elevation_sidecar_fixture.js).
#include "ants_assets/elevation_sidecar.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_assets/lvl_writer.hpp"
#include "ants_sim/sim_engine.hpp"
#include "../common/test_assert.hpp"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

using namespace ants::sim;
namespace fs = std::filesystem;

static int g_test_count = 0;
static int g_test_failures = 0;
static int g_assert_count = 0;

static void run_test_case(const std::string& name, const std::function<void()>& fn) {
    ++g_test_count;
    std::cout << "  RUNNING: " << name << " ... " << std::flush;
    const int prev = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == prev) std::cout << "PASSED\n";
}

namespace {

constexpr const char* kFixture = "tests/data/elevation_sidecar/mm_fixture.elev.json";
constexpr uint32_t kRows = 24, kCols = 44;

std::string read_text(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void write_text(const fs::path& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

/// A scratch directory holding a blank 24 x 44 map "blank.LVL" (and whatever sidecar a test puts next to it).
struct Scratch {
    fs::path dir;
    fs::path lvl;
    Scratch() {
        dir = fs::temp_directory_path() / "ants_test_elevation_sidecar_416";
        fs::remove_all(dir);
        fs::create_directories(dir);
        lvl = dir / "blank.LVL";
        std::vector<std::string> names(1344, ".");
        const ants::assets::LevelData blank = ants::assets::blank_level(kRows, kCols, names);
        const ants::assets::LevelWriteResult w = ants::assets::write_level(blank);
        if (!w.ok) std::cout << "\n    write_level: " << w.error << "\n";
        std::ofstream f(lvl, std::ios::binary);
        f.write(reinterpret_cast<const char*>(w.bytes.data()), static_cast<std::streamsize>(w.bytes.size()));
    }
    ~Scratch() { std::error_code ec; fs::remove_all(dir, ec); }
    void sidecar(const std::string& text) const { write_text(dir / "blank.elev.json", text); }
    void drop_sidecar() const { std::error_code ec; fs::remove(dir / "blank.elev.json", ec); }
    bool load(ants::assets::LevelData& level) const { ants::assets::LevelValidation v; const bool ok = level.load_from_file(lvl.string(), &v, ants::assets::LevelLimits{}); if (!ok) std::cout << "\n    load: " << v.describe() << "\n"; return ok; }
};

bool loads_flat(const Scratch& s) {
    ants::assets::LevelData level;
    if (!s.load(level) || level.elevation_sidecar) return false;
    SimulationEngine sim;
    sim.init(level, 7u);
    return !sim.grid().has_elevation() && !sim.grid().has_decks() && !sim.grid().canyon();
}

std::string fixture_with(const std::string& from, const std::string& to) {
    std::string t = read_text(kFixture);
    const size_t at = t.find(from);
    if (at != std::string::npos) t.replace(at, from.size(), to);
    return t;
}

TileCoord where(const SimulationEngine& sim, uint32_t id) {
    for (const auto& a : sim.get_ant_snapshots())
        if (a.id == id) return {a.tile_x, a.tile_y};
    return {-1, -1};
}

SimulationEngine engine_for_fixture(const Scratch& s, ants::assets::LevelData& level) {
    s.sidecar(read_text(kFixture));
    s.load(level);
    SimulationEngine sim;
    sim.init(level, 42u);
    return sim;
}

} // namespace

int main() {
    std::cout << "Running test_elevation_sidecar (Issue #416)...\n";
    const std::string fixture = read_text(kFixture);

    run_test_case("ES1. The real Map Maker fixture parses: size, tiers, slate ramp, four decks", [&] {
        ASSERT_FALSE(fixture.empty());
        ants::assets::ElevationSidecar sc;
        std::string err;
        ASSERT_TRUE(ants::assets::parse_elevation_sidecar(fixture, kRows, kCols, sc, &err));
        ASSERT_EQ(sc.rows, kRows);
        ASSERT_EQ(sc.columns, kCols);
        ASSERT_EQ(sc.height_at(19, 4), 120);   // Valley
        ASSERT_EQ(sc.height_at(19, 7), 240);   // Low Hill
        ASSERT_EQ(sc.height_at(13, 4), 720);   // Sheer Cliff block
        ASSERT_EQ(sc.height_at(9, 20), 480);   // Plateau
        ASSERT_EQ(sc.height_at(0, 0), 0);
        ASSERT_EQ(sc.height_at(10, 13), 80);   // the ramp climbs in steps of 80
        ASSERT_EQ(sc.height_at(10, 17), 400);
        ASSERT_EQ(sc.slate[10 * kCols + 12], 1);
        ASSERT_EQ(sc.slate[10 * kCols + 18], 1);
        ASSERT_EQ(sc.slate[10 * kCols + 19], 0);
        ASSERT_EQ(sc.platforms.size(), 4u);
        ASSERT_TRUE(sc.platforms[0].length == 3 && sc.platforms[0].depth == 2 && sc.platforms[0].food_points == 50);
        ASSERT_TRUE(sc.platforms[1].length == 4 && sc.platforms[1].depth == 3 && sc.platforms[1].food_points == 100);
        ASSERT_TRUE(sc.platforms[2].length == 5 && sc.platforms[2].depth == 3 && sc.platforms[2].food_points == 0);
        ASSERT_TRUE(sc.platforms[3].length == 2 && sc.platforms[3].depth == 2 && sc.platforms[3].food_points == 0);
        // out of range reads are 0, never a crash
        ASSERT_EQ(sc.height_at(kRows, 0), 0);
        ASSERT_EQ(sc.height_at(0, kCols + 5), 0);
    });

    run_test_case("ES2. Next to a map the sidecar is found and the Grid takes its heights, slate and decks", [&] {
        Scratch s;
        ants::assets::LevelData level;
        SimulationEngine sim = engine_for_fixture(s, level);
        ASSERT_TRUE(level.elevation_sidecar != nullptr);
        const Grid& g = sim.grid();
        ASSERT_TRUE(g.has_elevation());
        ASSERT_FALSE(g.canyon());
        ASSERT_EQ(g.decks().size(), 4u);
        ASSERT_EQ(sim.tile_elevation({4, 19}), 120);
        ASSERT_EQ(sim.tile_elevation({7, 19}), 240);
        ASSERT_EQ(sim.tile_elevation({4, 13}), 720);
        ASSERT_EQ(sim.tile_elevation({15, 10}), 240);   // mid-ramp
        ASSERT_EQ(sim.tile_elevation({19, 10}), 480);
        ASSERT_EQ(sim.tile_elevation({1, 1}), 0);
        ASSERT_TRUE(g.get_cell(14, 10).surface_type == SurfaceType::Slate);
        ASSERT_FALSE(g.get_cell(30, 10).surface_type == SurfaceType::Slate);
        // the sidecar's name as the Map Maker's download gives it is read too
        s.drop_sidecar();
        write_text(s.dir / "blank.elevation.json", fixture);
        ants::assets::LevelData by_download_name;
        ASSERT_TRUE(s.load(by_download_name));
        ASSERT_TRUE(by_download_name.elevation_sidecar != nullptr);
        // a level copied keeps its sidecar, a level read from memory has none
        ants::assets::LevelData copy = level;
        ASSERT_TRUE(copy.elevation_sidecar != nullptr);
    });

    run_test_case("ES3. Height tiers and the auto ramp walk, a sheer cliff blocks and knocks off", [&] {
        Scratch s;
        ants::assets::LevelData level;
        SimulationEngine sim = engine_for_fixture(s, level);
        // Valley (120) to Low Hill (240): a 120 step walks.
        const uint32_t tier = sim.spawn_unit(0, AntType::Worker, {2, 20});
        sim.issue_move_order(tier, {7, 20});
        for (int t = 0; t < 250; ++t) sim.tick();
        ASSERT_TRUE(where(sim, tier) == (TileCoord{7, 20}));
        // The slate ramp (10, 12..18) up to the 480 plateau: walks all the way to the top.
        const uint32_t climber = sim.spawn_unit(0, AntType::Worker, {10, 10});
        sim.issue_move_order(climber, {19, 10});
        for (int t = 0; t < 400; ++t) sim.tick();
        ASSERT_TRUE(where(sim, climber) == (TileCoord{19, 10}));
        ASSERT_EQ(sim.tile_elevation(where(sim, climber)), 480);
        // The sheer 720 block (rows 12..16, columns 3..8) from level ground: never entered.
        const uint32_t blocked = sim.spawn_unit(0, AntType::Worker, {5, 10});
        sim.issue_move_order(blocked, {5, 14});
        for (int t = 0; t < 300; ++t) {
            sim.tick();
            ASSERT_TRUE(sim.tile_elevation(where(sim, blocked)) != 720);
        }
        // Knocked off the south edge of the block, a victim falls from 720.
        bool fell = false;
        {
            SimulationEngine a;
            a.init(level, 42u);
            const uint32_t hitter = a.spawn_unit(0, AntType::Worker, {5, 15});
            const uint32_t victim = a.spawn_unit(1, AntType::Combat, {5, 16});
            ASSERT_EQ(a.tile_elevation({5, 16}), 720);
            a.set_unit_hp_for_scenario(victim, 6);
            a.execute_melee_attack(hitter, victim);
            for (int t = 0; t < 120; ++t) {
                a.tick();
                for (const auto& an : a.get_ant_snapshots())
                    if (an.id == victim && an.flight_drop_elev == 720) fell = true;
            }
        }
        ASSERT_TRUE(fell);
    });

    run_test_case("ES4. The 2x2, 3x2, 4x3 and 5x3 decks carry their riders to the other dock", [&] {
        Scratch s;
        ants::assets::LevelData level;
        SimulationEngine sim = engine_for_fixture(s, level);
        SimulationEngine twin(sim);
        struct Case { const char* name; TileCoord start; int ticks; TileCoord end; };
        const Case cases[] = {
            {"3x2", {20, 3}, 32 + 45 + 2, {28, 3}},
            {"4x3", {20, 9}, 32 + 45 + 2, {20, 17}},
            {"5x3", {30, 9}, 40 + 60 + 2, {38, 9}},
            {"2x2", {30, 16}, 8 + 16 + 2, {30, 20}},
        };
        uint32_t riders[4]{};
        for (int i = 0; i < 4; ++i) {
            riders[i] = sim.spawn_unit(0, AntType::Worker, cases[i].start);
            ASSERT_EQ(twin.spawn_unit(0, AntType::Worker, cases[i].start), riders[i]);
            ASSERT_TRUE(where(sim, riders[i]) == cases[i].start);
        }
        for (int t = 1; t <= 100 + 2; ++t) {
            sim.tick();
            twin.tick();
            ASSERT_EQ(sim.state_hash(), twin.state_hash());   // lockstep
            for (int i = 0; i < 4; ++i) {
                if (t == cases[i].ticks) ASSERT_TRUE(where(sim, riders[i]) == cases[i].end);
            }
        }
        // the decks are in the hash: a world that has run is not the world that has not
        ASSERT_TRUE(sim.state_hash() != engine_for_fixture(s, level).state_hash());
    });

    run_test_case("ES5. A deck's lunchbox is eaten on the move", [&] {
        Scratch s;
        ants::assets::LevelData level;
        SimulationEngine sim = engine_for_fixture(s, level);
        // p1 (3x2, 50 points) rides along row 3 .. 4; its lunchbox lies on the middle cell (column + 1, row + 1).
        const uint32_t forager = sim.spawn_unit(0, AntType::Worker, {20, 3});
        sim.issue_move_order(forager, {21, 4});
        bool harvested = false;
        for (int t = 0; t < 120 && !harvested; ++t) {
            sim.tick();
            for (const auto& a : sim.get_ant_snapshots())
                if (a.id == forager && a.carried_points == 50) harvested = true;
        }
        ASSERT_TRUE(harvested);
    });

    run_test_case("ES6. A missing, malformed, oversized or wrong sidecar leaves the map flat", [&] {
        Scratch s;
        ASSERT_TRUE(loads_flat(s));     // no file at all
        const std::vector<std::pair<const char*, std::string>> bad = {
            {"empty", ""},
            {"garbage", "this is not json"},
            {"truncated", fixture.substr(0, fixture.size() / 2)},
            {"trailing data", fixture + " 1"},
            {"not an object", "[1,2,3]"},
            {"other format", fixture_with("ants-elevation", "something-else")},
            {"unknown version", fixture_with("\"version\": 1", "\"version\": 2")},
            {"wrong rows", fixture_with("\"rows\": 24", "\"rows\": 25")},
            {"wrong columns", fixture_with("\"columns\": 44", "\"columns\": 45")},
            {"height too high", fixture_with("480", "99999")},
            {"duplicate key", "{\"format\":\"ants-elevation\",\"format\":\"ants-elevation\"}"},
            {"nested too deeply", std::string(200, '[') + std::string(200, ']')},
            {"run off the map", "{\"format\":\"ants-elevation\",\"version\":1,\"rows\":24,\"columns\":44,\"heights\":[[0,40,9,120]],\"slate\":[],\"platforms\":[]}"},
            {"negative run", "{\"format\":\"ants-elevation\",\"version\":1,\"rows\":24,\"columns\":44,\"heights\":[[-1,0,1,120]],\"slate\":[],\"platforms\":[]}"},
            {"fractional run", "{\"format\":\"ants-elevation\",\"version\":1,\"rows\":24,\"columns\":44,\"heights\":[[0,0,1.5,120]],\"slate\":[],\"platforms\":[]}"},
            {"deck off the map", "{\"format\":\"ants-elevation\",\"version\":1,\"rows\":24,\"columns\":44,\"heights\":[],\"slate\":[],\"platforms\":[{\"id\":\"p1\",\"a\":{\"row\":0,\"column\":0},\"b\":{\"row\":0,\"column\":43},\"length\":3,\"depth\":2,\"dwellMs\":1000,\"travelMs\":1000,\"food\":null}]}"},
            {"diagonal deck", "{\"format\":\"ants-elevation\",\"version\":1,\"rows\":24,\"columns\":44,\"heights\":[],\"slate\":[],\"platforms\":[{\"id\":\"p1\",\"a\":{\"row\":0,\"column\":0},\"b\":{\"row\":10,\"column\":10},\"length\":3,\"depth\":2,\"dwellMs\":1000,\"travelMs\":1000,\"food\":null}]}"},
            {"odd deck size", "{\"format\":\"ants-elevation\",\"version\":1,\"rows\":24,\"columns\":44,\"heights\":[],\"slate\":[],\"platforms\":[{\"id\":\"p1\",\"a\":{\"row\":0,\"column\":0},\"b\":{\"row\":0,\"column\":20},\"length\":7,\"depth\":7,\"dwellMs\":1000,\"travelMs\":1000,\"food\":null}]}"},
            {"unknown food", fixture_with("lunchbox50", "pizza")},
        };
        for (const auto& [name, text] : bad) {
            s.sidecar(text);
            ants::assets::ElevationSidecar sc;
            std::string err;
            if (ants::assets::parse_elevation_sidecar(text, kRows, kCols, sc, &err) || err.empty() || !sc.empty()) {
                std::cout << "\n    sidecar '" << name << "' was not refused cleanly\n";
                ASSERT_TRUE(false);
            }
            if (!loads_flat(s)) {
                std::cout << "\n    sidecar '" << name << "' did not leave the map flat\n";
                ASSERT_TRUE(false);
            }
        }
        // oversized (over 1 MiB): refused without being read into the parser
        s.sidecar(fixture + std::string(1100u * 1024u, ' '));
        ASSERT_TRUE(loads_flat(s));
        ants::assets::ElevationSidecar big;
        std::string err;
        ASSERT_FALSE(ants::assets::parse_elevation_sidecar(std::string(2u * 1024u * 1024u, ' '), kRows, kCols, big, &err));
        // a zero-sized map is no map a sidecar can describe
        ASSERT_FALSE(ants::assets::parse_elevation_sidecar(fixture, 0, kCols, big, &err));
        // the same file is good once it is a good file again
        s.sidecar(fixture);
        ants::assets::LevelData level;
        ASSERT_TRUE(s.load(level) && level.elevation_sidecar != nullptr);
    });

    run_test_case("ES7. A sidecar next to something that is not a .LVL path is never looked for", [&] {
        ASSERT_TRUE(ants::assets::elevation_sidecar_paths("maps/readme.txt").empty());
        ASSERT_TRUE(ants::assets::elevation_sidecar_paths("").empty());
        const auto paths = ants::assets::elevation_sidecar_paths("maps/My Map!.LVL");
        ASSERT_FALSE(paths.empty());
        ASSERT_EQ(paths.front(), std::string("maps/My Map!.elev.json"));
    });

    run_test_case("ES8. Back to a classic map: ISLANDS and SMALL are 100 % flat after a sidecar map (#405)", [&] {
        Scratch s;
        ants::assets::LevelData custom;
        SimulationEngine sim = engine_for_fixture(s, custom);
        ASSERT_TRUE(sim.grid().has_elevation() && sim.grid().has_decks());
        for (const char* name : {"assets/maps/ISLANDS.LVL", "assets/maps/SMALL.LVL"}) {
            ants::assets::LevelData classic;
            ASSERT_TRUE(classic.load_from_file(name));
            ASSERT_TRUE(classic.elevation_sidecar == nullptr);
            sim.init(classic, 42u);
            const Grid& g = sim.grid();
            ASSERT_FALSE(g.has_elevation());
            ASSERT_FALSE(g.has_decks());
            ASSERT_FALSE(g.canyon());
            ASSERT_EQ(g.decks().size(), 0u);
            bool all_flat = true;
            for (uint32_t y = 0; y < g.height(); ++y)
                for (uint32_t x = 0; x < g.width(); ++x)
                    if (g.get_cell(x, y).elevation != 0) all_flat = false;
            ASSERT_TRUE(all_flat);
            for (int t = 0; t < 40; ++t) sim.tick();   // and the tick does not move any deck
            ASSERT_FALSE(sim.grid().has_decks());
            // the same engine goes to the sidecar map again and back
            sim.init(custom, 42u);
            ASSERT_TRUE(sim.grid().has_elevation() && sim.grid().decks().size() == 4u);
        }
        // a fresh Grid object reused for another level is cleared the same way
        Grid grid;
        ASSERT_TRUE(grid.init_from_level(custom));
        ASSERT_TRUE(grid.has_decks());
        ants::assets::LevelData small;
        ASSERT_TRUE(small.load_from_file("assets/maps/SMALL.LVL"));
        ASSERT_TRUE(grid.init_from_level(small));
        ASSERT_FALSE(grid.has_elevation());
        ASSERT_FALSE(grid.has_decks());
    });

    run_test_case("ES9. RAMPDEMO and the Grand Canyon keep their built-in layouts", [&] {
        ants::assets::LevelData ramp;
        ASSERT_TRUE(ramp.load_from_file("assets/maps/RAMPDEMO.LVL"));
        ASSERT_TRUE(ramp.elevation_sidecar == nullptr);
        SimulationEngine sim;
        sim.init(ramp, 42u);
        ASSERT_TRUE(sim.grid().has_elevation());
        ASSERT_FALSE(sim.grid().has_decks());
        ASSERT_FALSE(sim.grid().canyon());

        ants::assets::LevelData canyon;
        ASSERT_TRUE(canyon.load_from_file("assets/maps/GRANDCANYON.LVL"));
        ASSERT_TRUE(canyon.elevation_sidecar == nullptr);
        sim.init(canyon, 42u);
        ASSERT_TRUE(sim.grid().canyon());
        ASSERT_FALSE(sim.grid().has_decks());
        ASSERT_EQ(sim.tile_elevation({16, 7}), 720);
        ASSERT_EQ(sim.tile_elevation({21, 7}), 0);
        ASSERT_TRUE(sim.grid().platforms()[0].docked());
    });

    std::cout << "\ntest_elevation_sidecar: " << g_test_count << " cases, " << g_assert_count << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
