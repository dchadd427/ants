// VOLCANO.LVL and the telegraphed map hazard system (#418).
#include "ants_sim/sim_engine.hpp"
#include "ants_sim/map_hazard.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_assets/lvl_parser.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace ants::sim;

namespace {

int g_checks = 0;

void require(bool ok, const std::string& message) {
    ++g_checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message.c_str());
        std::exit(1);
    }
}

ants::assets::LevelData load(const char* name) {
    ants::assets::LevelData level;
    require(level.load_from_file(std::string("assets/maps/") + name), std::string("load ") + name);
    return level;
}

const AntSnapshot* find(const std::vector<AntSnapshot>& ants, uint32_t id) {
    for (const auto& a : ants)
        if (a.id == id) return &a;
    return nullptr;
}

int hp_of(const SimulationEngine& sim, uint32_t id) {
    const auto ants = sim.get_ant_snapshots();
    const auto* a = find(ants, id);
    return a ? static_cast<int>(a->hp) : -1;
}

using MH = MapHazardSystem;
constexpr uint64_t kWarnAt = MH::kStartDelay;                        // vent 0, first eruption
constexpr uint64_t kLavaAt = kWarnAt + MH::kWarning + MH::kErupting;
constexpr uint64_t kCoolAt = kLavaAt + MH::kActiveLava;
constexpr uint64_t kIdleAt = kCoolAt + MH::kCooling;

void test_layout() {
    const auto level = load("VOLCANO.LVL");
    SimulationEngine sim;
    sim.init(level, 418u);
    const Grid& g = sim.grid();
    require(g.volcano() && g.canyon(), "VOLCANO.LVL is a volcano and a canyon-family map");
    require(g.width() == 44u && g.height() == 36u, "44 x 36");
    require(g.anthills().size() == 4u, "four team bases");
    int west = 0, east = 0;
    for (const auto& ah : g.anthills()) (ah.x < 22 ? west : east)++;
    require(west == 2 && east == 2, "two bases on each basalt terrace");
    require(g.platforms().size() == 3u, "three flying decks");
    static_assert(MovingPlatform::width == 4 && MovingPlatform::depth == 3, "4x3 decks");
    for (const auto& p : g.platforms()) {
        require(g.food_object_at_cell({p.col() + 2, p.row + 1}) >= 0, "centerpiece food on every deck");
        require(g.elevation_at(p.col() + 1, p.row + 1) == MovingPlatform::rim, "deck flies at rim height");
    }
    require(g.elevation_at(21, 12) == 0 && g.elevation_at(3, 12) == 720 && g.elevation_at(40, 12) == 720,
            "molten caldera between two terraces");
    const auto& hz = g.hazards();
    require(hz.active() && hz.vent_count() == 4u, "four active vents");
    // Every cone is solid rock on a terrace; every target patch is open terrace ground that is clear of the bases,
    // the food, the cones and the power-ups.
    for (size_t i = 0; i < hz.vent_count(); ++i) {
        const auto& v = hz.vent_layout(i);
        for (int dy = 0; dy < 2; ++dy)
            for (int dx = 0; dx < 2; ++dx) {
                const TileCoord c{v.cone.x + dx, v.cone.y + dy};
                require(g.is_solid_object(c) && g.elevation_at(c) == 720 && hz.vent_cell(c.x, c.y), "solid cone on the rim");
            }
        for (const auto& t : v.targets) {
            require((t.x < 22) == (v.cone.x < 22), "target on the vent's own terrace");
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const TileCoord c{t.x + dx, t.y + dy};
                    const std::string at = std::to_string(c.x) + "," + std::to_string(c.y);
                    require(g.in_bounds(c) && c.y > 0, "patch in bounds " + at);
                    require(g.elevation_at(c) == 720, "patch on the terrace " + at);
                    require(!g.is_solid_object(c) && !g.has_powerup_at(c), "patch on open ground " + at);
                    require(g.food_object_at_cell(c) < 0, "patch clear of food " + at);
                    require(!hz.vent_cell(c.x, c.y), "patch clear of cones " + at);
                    for (const auto& ah : g.anthills())
                        require(!(c.x >= ah.x - 1 && c.x <= ah.x + 4 && c.y >= ah.y - 1 && c.y <= ah.y + 4),
                                "patch clear of bases " + at);
                }
        }
    }
    int powerups = 0;
    for (uint32_t y = 0; y < g.height(); ++y)
        for (uint32_t x = 0; x < g.width(); ++x)
            if (g.has_powerup_at({static_cast<int32_t>(x), static_cast<int32_t>(y)})) ++powerups;
    require(powerups == 8, "four mirrored power-ups on each terrace");
}

void test_cycle() {
    // Pure cycle: Idle -> Warning -> Erupting -> ActiveLava -> Cooling -> Idle, then the next target.
    require(MH::vent_state(0, 0).phase == HazardPhase::Idle, "calm start");
    require(MH::vent_state(0, kWarnAt - 1).phase == HazardPhase::Idle, "idle before the first warning");
    require(MH::vent_state(0, kWarnAt).phase == HazardPhase::Warning, "warning");
    require(MH::kWarning * 50 >= 3000 && MH::kWarning * 50 <= 3500, "3.0-3.5 s telegraph");
    require(MH::kActiveLava * 50 >= 5000 && MH::kActiveLava * 50 <= 6000, "5-6 s lava pool");
    require(MH::vent_state(0, kLavaAt - 1).phase == HazardPhase::Erupting, "erupting");
    require(MH::vent_state(0, kLavaAt).phase == HazardPhase::ActiveLava, "active lava");
    require(MH::vent_state(0, kCoolAt).phase == HazardPhase::Cooling, "cooling");
    require(MH::vent_state(0, kIdleAt).phase == HazardPhase::Idle, "idle again");
    require(MH::vent_state(0, kWarnAt + MH::kPeriod).phase == HazardPhase::Warning &&
            MH::vent_state(0, kWarnAt + MH::kPeriod).eruption == 1u, "next eruption one period later");
    const auto first = MH::vent_state(0, kWarnAt).target;
    const auto second = MH::vent_state(0, kWarnAt + MH::kPeriod).target;
    require(first.x != second.x || first.y != second.y, "targets rotate");
    const auto& vents = MH::volcano_vents();
    require(MH::vent_state(1, kWarnAt).phase == HazardPhase::Idle &&
            MH::vent_state(1, kWarnAt + static_cast<uint64_t>(vents[1].offset)).phase == HazardPhase::Warning, "vents erupt in turn");
    for (size_t v = 1; v < MH::kVentCount; ++v)
        require(vents[v].offset > vents[v - 1].offset && vents[v].offset < MH::kPeriod, "staggered offsets");
    // The west volley (north-west, then south-west) overlaps: a pool burns while its neighbour is telegraphed.
    require(MH::vent_state(0, kLavaAt + 20).phase == HazardPhase::ActiveLava &&
            MH::vent_state(1, kLavaAt + 20).phase == HazardPhase::Warning, "west volley");
    // Warning and lava never overlap for one vent, so a patch is always telegraphed first.
    for (uint64_t t = 0; t < 4u * MH::kPeriod; ++t)
        for (size_t v = 0; v < MH::kVentCount; ++v) {
            const auto s = MH::vent_state(v, t);
            if (s.phase == HazardPhase::ActiveLava && s.phase_tick == 0) {
                const auto before = MH::vent_state(v, t - MH::kErupting - MH::kWarning);
                require(before.phase == HazardPhase::Warning && before.phase_tick == 0 &&
                        before.target.x == s.target.x && before.target.y == s.target.y, "lava always telegraphed on the same patch");
            }
        }
    // The engine follows the pure cycle tick by tick.
    const auto level = load("VOLCANO.LVL");
    SimulationEngine sim;
    sim.init(level, 7u);
    for (uint64_t i = 0; i < 2u * MH::kPeriod; ++i) {
        sim.tick();
        const uint64_t tick = sim.current_tick();
        for (size_t v = 0; v < MH::kVentCount; ++v) {
            const auto want = MH::vent_state(v, tick);
            const auto& got = sim.grid().hazards().vent(v);
            require(got.phase == want.phase && got.phase_tick == want.phase_tick, "engine vent state follows the tick");
        }
    }
}

void test_damage() {
    const auto level = load("VOLCANO.LVL");
    SimulationEngine sim, twin;
    sim.init(level, 99u);
    twin.init(level, 99u);
    const auto centre = MH::volcano_vents()[0].targets[0];
    const TileCoord hot{centre.x, centre.y};
    const TileCoord edge{centre.x + 1, centre.y};
    // stayer: never moves. leaver: steps off after two burns. late: walks on during Cooling.
    const uint32_t stayer = sim.spawn_unit(0, AntType::Worker, hot);
    const uint32_t leaver = sim.spawn_unit(1, AntType::Worker, edge);
    require(twin.spawn_unit(0, AntType::Worker, hot) == stayer && twin.spawn_unit(1, AntType::Worker, edge) == leaver, "twin ants");
    const TileCoord safe{centre.x + 4, centre.y};
    int stayer_hp = hp_of(sim, stayer);
    int leaver_hp = hp_of(sim, leaver);
    require(stayer_hp == 10 && leaver_hp == 10, "full health");
    bool stayer_died = false;
    int burns_seen = 0;
    uint64_t left_at = 0;
    int exit_hp = -1;
    while (sim.current_tick() < kIdleAt + 5) {
        sim.tick();
        twin.tick();
        const uint64_t tick = sim.current_tick();
        require(sim.state_hash() == twin.state_hash(), "lock-step hash at tick " + std::to_string(tick));
        const int hp_s = hp_of(sim, stayer);
        const int hp_l = hp_of(sim, leaver);
        const bool lava = sim.grid().hazards().lava_at(hot.x, hot.y);
        require(lava == (tick >= kLavaAt && tick < kCoolAt), "lava only during ActiveLava");
        if (tick < kLavaAt) {
            require(hp_s == 10 && hp_l == 10, "no damage while warned or erupting");
            if (tick >= kWarnAt) require(sim.grid().hazards().warning_at(hot.x, hot.y), "telegraphed target");
        } else if (tick < kCoolAt && !stayer_died) {
            const int lava_ticks = static_cast<int>(tick - kLavaAt);
            const int want = 10 - (lava_ticks / MH::kBurnInterval + 1);
            if (want > 0) require(hp_s == want, "continuous burn while stationary (tick " + std::to_string(tick) + ")");
            if (hp_s <= 0 || hp_s == -1 || want <= 0) stayer_died = true;
        }
        if (hp_l < leaver_hp) ++burns_seen;
        if (left_at == 0 && tick >= kLavaAt && burns_seen == 2) {
            sim.issue_move_order(leaver, safe);
            twin.issue_move_order(leaver, safe);
            left_at = tick;
        }
        if (left_at != 0) {
            const auto ants = sim.get_ant_snapshots();
            const auto* l = find(ants, leaver);
            require(l != nullptr, "the leaver survives");
            const bool off = !MH::in_patch(centre, l->tile_x, l->tile_y);
            if (off && exit_hp < 0) exit_hp = hp_l;
            if (exit_hp >= 0) require(hp_l == exit_hp, "off the lava, no more burn (tick " + std::to_string(tick) + ")");
        }
        leaver_hp = hp_l;
        if (tick == kCoolAt) {
            const uint32_t late = sim.spawn_unit(2, AntType::Worker, {hot.x - 1, hot.y});
            require(twin.spawn_unit(2, AntType::Worker, {hot.x - 1, hot.y}) == late, "late twin");
            for (int i = 0; i < MH::kCooling + 10; ++i) {
                sim.tick();
                twin.tick();
                require(hp_of(sim, late) == 10, "cooling lava is safe");
            }
        }
    }
    require(stayer_died, "a stationary ant dies on the lava");
    const int lethal_ticks = 10 * MH::kBurnInterval;
    require(lethal_ticks < MH::kActiveLava, "standing still is lethal before the pool cools");
    require(left_at != 0 && exit_hp >= 7, "the leaver walked off after a few burns");
    require(hp_of(sim, leaver) == exit_hp, "moving off stops the damage at once");
}

void test_isolation() {
    // #405: classic maps never get a hazard, a caldera, elevation or decks, also after a volcano match.
    const auto volcano = load("VOLCANO.LVL");
    for (const char* name : {"ISLANDS.LVL", "SMALL.LVL", "RAMPDEMO.LVL", "GRANDCANYON.LVL"}) {
        const auto level = load(name);
        SimulationEngine fresh;
        fresh.init(level, 1u);
        require(!fresh.grid().volcano() && fresh.grid().hazards().vent_count() == 0u && !fresh.grid().hazards().active(),
                std::string(name) + " has no hazards");
        SimulationEngine reused;
        reused.init(volcano, 1u);
        for (int i = 0; i < 400; ++i) reused.tick();
        reused.init(level, 1u);
        require(!reused.grid().volcano() && reused.grid().hazards().vent_count() == 0u, std::string(name) + " resets the hazards");
        require(reused.grid().canyon() == fresh.grid().canyon() && reused.grid().has_elevation() == fresh.grid().has_elevation(),
                std::string(name) + " resets caldera and elevation");
        require(reused.state_hash() == fresh.state_hash(), std::string(name) + " after a volcano equals a fresh engine");
        for (int i = 0; i < 300; ++i) {
            fresh.tick();
            reused.tick();
        }
        require(reused.state_hash() == fresh.state_hash(), std::string(name) + " stays identical");
        bool any = false;
        for (uint32_t y = 0; y < fresh.grid().height(); ++y)
            for (uint32_t x = 0; x < fresh.grid().width(); ++x)
                any = any || fresh.grid().hazards().lava_at(static_cast<int32_t>(x), static_cast<int32_t>(y)) ||
                      fresh.grid().hazards().warning_at(static_cast<int32_t>(x), static_cast<int32_t>(y));
        require(!any, std::string(name) + " has no lava tiles");
    }
    for (const char* name : {"ISLANDS.LVL", "SMALL.LVL"}) {
        SimulationEngine sim;
        sim.init(volcano, 3u);
        sim.init(load(name), 3u);
        require(!sim.grid().canyon() && !sim.grid().has_elevation(), std::string(name) + " flat after the volcano");
    }
}

void test_bots() {
    struct Sink final : CommandSink {
        explicit Sink(SimulationEngine& engine) : sim(engine) {}
        SimulationEngine& sim;
        CommandResult submit(const Command& c) override { return sim.apply_command(c); }
    };
    const auto level = load("VOLCANO.LVL");
    SimulationEngine sim;
    sim.init(level, 418u);
    Sink sink(sim);
    ants::ai::BotController bots(sim, 418u);
    std::string error;
    for (uint8_t seat = 0; seat < 4; ++seat) require(bots.add(ants::ai::BotSpec{seat}, sink, error), "seat bot");
    for (int tick = 0; tick < 2400; ++tick) {
        sim.tick();
        bots.on_tick(sim);
        for (const auto& ant : sim.get_ant_snapshots())
            require(sim.grid().in_bounds(ant.tile_x, ant.tile_y), "bot ant inside the map");
        const auto& s0 = sim.grid().hazards().vent(0);
        if (s0.phase == HazardPhase::Warning || s0.phase == HazardPhase::ActiveLava)
            require(ants::ai::is_hazard_tile(sim.grid(), {s0.target.x, s0.target.y}, AntType::Worker), "bots see the telegraph and the lava");
    }
    for (uint8_t seat = 0; seat < 4; ++seat) require(bots.stats(seat).released > 0, "bot issued commands");
}

} // namespace

int main() {
    test_layout();
    test_cycle();
    test_damage();
    test_isolation();
    test_bots();
    std::printf("test_volcano_hazards: %d checks passed\n", g_checks);
    return 0;
}
