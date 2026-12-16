// The defence batch (docs/BOT_PEOPLE.md, "Step 1: everyone hits back"; include/ants_ai/defence.hpp): a Hard bot answers a blow of an enemy ant with every ant that can strike, the struck ant first, as many
// as the enemy has near the target and one more, and keeps the fight up through the target's hit clips while its force is at least 60 percent as strong as the enemy's. Medium and Easy are as they were. Hand-made worlds
// (b41_helpers.hpp), quick enough for suite 2.20.
//
//   AI35.1  a Thief, a Fire Ant and a Bomber (empty, 10 hit points) answer a blow on a neighbour, a job's ants only after the free ones, nobody from beyond the reach; without the batch they do not
//   AI35.2  who never answers: the wall keeper while a thief threatens, a Thief in its raid clip or about to raid, a carrier, an ant with 3 hit points, the island play's crew, the tasks of a rank that the fight cannot take from
//   AI35.3  the struck ant answers first: with Combat Ants all round, which the level's defenders would all be, it is still a defender and its order is in the first release
//   AI35.4  three enemy workers that strike one ant: four defenders (3 + 1); one: three; six weak ones: five (the cap)
//   AI35.5  a fight at equal strength is kept through the target's hit clip and ends in a kill; one below the enemy's is called off at the look, before an ant is taken; one that falls below ends at the next look
//   AI35.6  Medium and Easy as shipped are as before: the same counters and state hash whatever the numbers of the batch say; the shipped plans of every level pin the batch
//   AI35.7  the edges: the silence that ends a fight (5 x the linger time), the walk check across a channel, carriers that are no fighters, victims beyond the number wanted, the raid tile of the own hill
//            and of the ally's, the guard stance, the enemy ants that are weighed
//   AI35.8  the intruder tally of the arena: an enemy Fire Ant that comes into a base is one intrusion with its ticks, its death there a kill; a Worker, an own Fire Ant and an ant far away are none
//   AI35.9  who is an intruder (intruder_post): an enemy that plants a bomb or puts out fire within 2 tiles of the own thief hole or gate ring, a Fire Ant that stands on one of those tiles; not one 3 tiles away, an own ant, a Thief on the ring, the ring with hole_only
//   AI35.10 an enemy Fire Ant that puts out the walls of the thief hole is fought at every level, Easy included, the Fire Ant of the walls among the ants sent, and it is struck
//   AI35.11 an enemy Fire Ant that fires the gate in is still fought after the walls of the ring go out
//   AI35.12 an intruder is chased out of the base, walking or not, and no further: no strike order at a look that sees it outside, the fight has ended
//   AI35.14 the bench bot rival: each style does its work (puts out the victim's hole walls, fires its gate in, bombs its own hole, nothing), keeps a keeper, strikes back; the seeds draw every style
//   AI35.13 the walls of the hole are not lit while the enemy Fire Ant that put one out is in the base, unless a Thief is about to raid, and never with an enemy next to the tile; the fight of an intruder is called off against a stronger force
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/defence.hpp"
#include "ants_ai/standard_bot.hpp"
#include "b41_helpers.hpp"
#include "bench_aggressor.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

// The plan of a level with nothing but the fights that answer a blow in play: no hunt of the wounded, no assault, no mines, no kill batch. `batch` false: the defence batch is taken out as well
LevelPlan defence_plan(Level level, bool batch = true) {
    LevelPlan p = peace_plan(level);
    without_kill_batch(p);
    p.hunt = false;
    p.catchup = false;
    p.endgame = false;
    if (!batch) without_defence_batch(p);
    return p;
}

// The commands of one kind that the rig's bot proposed at or after `from`
std::vector<const Command*> proposed_since(const Rig& rig, CommandType type, uint64_t from) {
    std::vector<const Command*> out;
    for (const auto& e : rig.proposed) {
        if (e.first >= from && e.second.type == type) out.push_back(&e.second);
    }
    return out;
}

bool names(const Command& c, uint32_t ant) {
    for (const uint32_t a : c.ants) {
        if (a == ant) return true;
    }
    return false;
}

const AntView* view_of(const BotView& view, uint32_t id) {
    for (const AntView& a : view.mine()) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

// What a rig's fight task did: the ants that were ever defenders of the fight against `enemy` and the most that were at once
struct Seen {
    std::set<uint32_t> ever;
    size_t most{0};
};

void watch_fight(Rig& rig, uint32_t enemy, Seen& seen) {
    const std::vector<uint32_t> now = rig.as<StandardBot>().fight().defenders_of(enemy);
    for (const uint32_t d : now) seen.ever.insert(d);
    seen.most = std::max(seen.most, now.size());
}

}  // namespace

void run_defence_tests() {
    TEST_CASE("AI35.1 A Thief, A Fire Ant And A Bomber (Empty, 10 Hit Points) Of A Hard Bot Answer A Blow On A Neighbour: Each Is A Defender And Gets A Strike Order; The Ants That A Job Holds Come After The Free Ones, Nobody Comes From Beyond The Reach; Without The Batch (The Old Rule) None Of Them Does")
    {
        for (const sim::AntType kind : {sim::AntType::Thief, sim::AntType::Fire, sim::AntType::Bomber}) {
            for (const bool batch : {true, false}) {
                sim::SimulationEngine sim;
                empty_field(sim, 351);
                const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
                const uint32_t special = sim.spawn_unit(0, kind, TileCoord{24, 21});
                const uint32_t far_a = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{44, 44});
                const uint32_t far_b = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{45, 44});
                const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 17});
                Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard, batch)), 4, 4);
                rig.run(3);
                Seen seen;
                for (int t = 0; t < 160; ++t) {
                    keep_attacking(sim, 1, enemy, victim);
                    rig.tick();
                    watch_fight(rig, enemy, seen);
                }
                ASSERT_TRUE(sim.get_unit(victim).hp < 10 || !alive(sim, victim));                         // (the premise: the neighbour was struck)
                size_t orders_for_special = 0;
                for (const Command* c : proposed_since(rig, CommandType::GroupAttack, 0)) orders_for_special += names(*c, special) ? 1u : 0u;
                if (batch) {
                    ASSERT_TRUE(seen.ever.count(special) != 0);
                    ASSERT_TRUE(orders_for_special >= 1u);
                    ASSERT_TRUE(seen.ever.count(far_a) == 0 && seen.ever.count(far_b) == 0);               // (28 tiles away: beyond the reach of a defender)
                } else {
                    ASSERT_TRUE(seen.ever.count(special) == 0);
                    ASSERT_EQ(orders_for_special, 0u);
                }
            }
        }
        // the ants that a job holds are taken after the free ones: a Thief of the raid task stands nearest, two free workers a little further, and the fight takes the struck ant and the two workers
        {
            sim::SimulationEngine sim;
            empty_field(sim, 352);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            const uint32_t thief = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{23, 19});
            const uint32_t free_a = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{26, 22});
            const uint32_t free_b = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{26, 23});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{44, 44});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 17});
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard)), 4, 4);
            rig.run(3);
            ASSERT_TRUE(rig.as<StandardBot>().ledger_for_labs().claim(thief, StandardBot::kRaids));
            Seen seen;
            for (int t = 0; t < 160; ++t) {
                keep_attacking(sim, 1, enemy, victim);
                rig.tick();
                rig.as<StandardBot>().ledger_for_labs().claim(thief, StandardBot::kRaids);                  // (the raid task holds it whenever the fight lets go)
                watch_fight(rig, enemy, seen);
            }
            ASSERT_TRUE(seen.ever.count(victim) != 0 && seen.ever.count(free_a) != 0 && seen.ever.count(free_b) != 0);
            ASSERT_TRUE(seen.ever.count(thief) == 0);
        }
    } TEST_END();

    TEST_CASE("AI35.2 Who Never Answers (can_defend): The Wall Keeper While A Thief Threatens, A Thief In Its Raid Clip Or One Of The Raid Task Near The Raid Tile Of An Enemy Hill, A Carrier, An Ant With 3 Hit Points, The Island Play's Crew, An Ant Of A Task The Fights Cannot Take From, One That Stands On A Power-Up Or Is Stunned; The Ants Of A Pick-Up, A Wall, A Mine Or The Economy May Be Taken")
    {
        sim::SimulationEngine sim;
        empty_field(sim, 353);
        const uint32_t plain = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{20, 20});
        const uint32_t keeper = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{22, 20});
        const uint32_t raider = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{50, 9});                // 3 tiles from the raid tile of the hill of seat 1
        const uint32_t far_raider = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{30, 30});
        const uint32_t free_thief = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{51, 9});
        const uint32_t carrier = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{24, 20});
        sim.get_unit(carrier).holding = 1;
        sim.get_unit(carrier).carried_points = 20;
        const uint32_t hurt = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{26, 20});
        sim.get_unit(hurt).hp = 3;
        const uint32_t crew = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{28, 20});
        const uint32_t digger = sim.spawn_unit(0, sim::AntType::Swimmer, TileCoord{30, 20});
        const uint32_t fighter = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{32, 20});            // (held by another fight)
        const uint32_t gate = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{34, 20});              // (held by a gate goal, rank 6)
        const uint32_t trip = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{36, 20});              // (a pick-up trip, rank 3)
        const uint32_t miner = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{38, 20});             // (the mines, rank 4)
        const uint32_t walker = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{40, 20});            // (the economy, rank 1)
        const uint32_t on_power_up = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{42, 20});
        sim.grid_mut().place_powerup(42, 20, 2);
        const uint32_t stunned = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{20, 24});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{50, 20});
        const MapInfo map(sim);
        const HillInfo& foe = map.hill(1);
        ASSERT_TRUE(foe.present);
        const BotView view = BotView::build(sim, 0, &map);
        ASSERT_TRUE(view_of(view, raider) != nullptr && view_of(view, raider)->tile.chebyshev_dist(foe.raid) <= 6);                  // (the premise: within 6 tiles of the raid tile)
        ASSERT_TRUE(view_of(view, far_raider) != nullptr && view_of(view, far_raider)->tile.chebyshev_dist(foe.raid) > 6);
        AntLedger ledger;
        ledger.set_rank(StandardBot::kFight, 5);
        ledger.set_rank(StandardBot::kRush, 5);
        ledger.set_rank(StandardBot::kGateGoals, 6);
        ledger.set_rank(StandardBot::kRaids, 3);
        ledger.set_rank(StandardBot::kPowerUps, 3);
        ledger.set_rank(StandardBot::kIslands, 3);
        ledger.set_rank(StandardBot::kExpedition, 3);
        ledger.set_rank(StandardBot::kMines, 4);
        ledger.set_rank(StandardBot::kHarvest, 1);
        ASSERT_TRUE(ledger.claim(raider, StandardBot::kRaids));
        ASSERT_TRUE(ledger.claim(far_raider, StandardBot::kRaids));
        ASSERT_TRUE(ledger.claim(crew, StandardBot::kExpedition));
        ASSERT_TRUE(ledger.claim(digger, StandardBot::kIslands));
        ASSERT_TRUE(ledger.claim(fighter, StandardBot::kFight));
        ASSERT_TRUE(ledger.claim(gate, StandardBot::kGateGoals));
        ASSERT_TRUE(ledger.claim(trip, StandardBot::kPowerUps));
        ASSERT_TRUE(ledger.claim(miner, StandardBot::kMines));
        ASSERT_TRUE(ledger.claim(walker, StandardBot::kHarvest));
        Tactics tactics;
        const auto can = [&](uint32_t id, bool struck = false) {
            const AntView* a = view_of(view, id);
            return a != nullptr && can_defend(view, *a, tactics, ledger, map, struck);
        };
        ASSERT_TRUE(can(plain));
        // the Fire Ant that keeps the walls: out of the fight while a thief threatens, as free as any other when none does
        ASSERT_TRUE(can(keeper));
        tactics.wall_keeper = keeper;
        ASSERT_TRUE(can(keeper));
        tactics.wall_demand = true;
        ASSERT_FALSE(can(keeper));
        ASSERT_TRUE(can(plain));
        // a Thief of the raid task near the raid tile of an enemy hill is about to raid; far from it, or not of the raid task, it may be taken; in its raid clip it takes no order at all
        ASSERT_FALSE(can(raider));
        ASSERT_TRUE(can(far_raider));
        ASSERT_TRUE(can(free_thief));
        {
            AntView clip = *view_of(view, free_thief);
            clip.state = sim::UnitState::Infiltrating;
            ASSERT_FALSE(clip.takes_orders());
            ASSERT_FALSE(can_defend(view, clip, tactics, ledger, map));
            ASSERT_FALSE(can_defend(view, clip, tactics, ledger, map, true));
        }
        // a carrier, an ant with 3 hit points (4 is enough), a stunned ant, one on a power-up
        ASSERT_FALSE(can(carrier));
        ASSERT_FALSE(can(hurt));
        {
            AntView four = *view_of(view, hurt);
            four.hp = 4;
            ASSERT_TRUE(can_defend(view, four, tactics, ledger, map));
            four.hp = 3;
            ASSERT_FALSE(can_defend(view, four, tactics, ledger, map));
        }
        ASSERT_FALSE(can(on_power_up));
        {
            AntView stun = *view_of(view, stunned);
            stun.state = sim::UnitState::Stunned;
            ASSERT_FALSE(can_defend(view, stun, tactics, ledger, map));
            ASSERT_FALSE(can_defend(view, stun, tactics, ledger, map, true));
        }
        // the hit clip: an ant in it takes no order, and may still be taken when it is the one that was struck
        {
            AntView clip = *view_of(view, plain);
            clip.state = sim::UnitState::Flinch;
            ASSERT_FALSE(can_defend(view, clip, tactics, ledger, map));
            ASSERT_TRUE(can_defend(view, clip, tactics, ledger, map, true));
            clip.state = sim::UnitState::Knockback;
            ASSERT_FALSE(can_defend(view, clip, tactics, ledger, map));
            ASSERT_TRUE(can_defend(view, clip, tactics, ledger, map, true));
        }
        // the island play's crew and diggers, another fight's ants, a gate goal's: never; a pick-up trip's, the mines' and the economy's: they may
        ASSERT_FALSE(can(crew));
        ASSERT_FALSE(can(digger));
        ASSERT_FALSE(can(fighter));
        ASSERT_FALSE(can(gate));
        ASSERT_TRUE(can(trip));
        ASSERT_TRUE(can(miner));
        ASSERT_TRUE(can(walker));
    } TEST_END();

    TEST_CASE("AI35.3 The Struck Ant Answers First: With Three Combat Ants Near It, Which The Level's Three Defenders Would All Be (A Combat Ant Comes First), The Struck Worker Is Still One Of The Defenders And Its Order Is In The First Release After The Blow; Without The Rule It Is Neither")
    {
        for (const bool rule : {true, false}) {
            // the three defenders of the level would all be Combat Ants (they come first); the struck ant is first all the same
            {
                sim::SimulationEngine sim;
                empty_field(sim, 355);
                const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
                for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Combat, TileCoord{22 + i, 25});
                sim.spawn_unit(0, sim::AntType::Worker, TileCoord{44, 44});
                const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
                LevelPlan plan = defence_plan(Level::Hard);
                plan.victim_answers = rule;
                Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
                rig.run(12);
                sim.get_unit(victim).hp = 9;                                                              // (a blow that the view shows, with no hit clip: the worker takes orders)
                const uint64_t blow = sim.current_tick();
                Seen seen;
                for (int t = 0; t < 40; ++t) {
                    rig.tick();
                    watch_fight(rig, enemy, seen);
                }
                const std::vector<const Command*> first = proposed_since(rig, CommandType::GroupAttack, blow);
                ASSERT_FALSE(first.empty());
                ASSERT_EQ(names(*first.front(), victim), rule);
                ASSERT_EQ(seen.ever.count(victim) != 0, rule);
            }
        }
    } TEST_END();

    TEST_CASE("AI35.4 How Many Answer: Against Three Enemy Workers That Strike One Ant The Hard Bot Sends Four Defenders (The Level's Three And One More), Against One Three, Against Six That Are Down To 3 Hit Points Five (The Cap); Without The Batch Three In Every Case")
    {
        struct Case {
            size_t enemies;
            unsigned enemy_hp;
            size_t wanted;
        };
        for (const Case& k : {Case{1, 10, 3}, Case{3, 10, 4}, Case{6, 3, 5}}) {
            for (const bool batch : {true, false}) {
                sim::SimulationEngine sim;
                empty_field(sim, 356);
                const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
                for (int i = 0; i < 9; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21 + i % 3, 22 + i / 3});
                std::vector<uint32_t> enemies;
                for (size_t i = 0; i < k.enemies; ++i) {
                    enemies.push_back(sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21 + static_cast<int32_t>(i % 3), 17 - static_cast<int32_t>(i / 3)}));
                    sim.get_unit(enemies.back()).hp = static_cast<uint8_t>(k.enemy_hp);
                }
                Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard, batch)), 4, 4);
                rig.run(3);
                size_t most = 0;
                for (int t = 0; t < 120; ++t) {
                    for (const uint32_t e : enemies) keep_attacking(sim, 1, e, victim);
                    rig.tick();
                    for (const uint32_t e : enemies) most = std::max(most, rig.as<StandardBot>().fight().defenders_of(e).size());
                }
                ASSERT_EQ(most, batch ? k.wanted : size_t{3});
            }
        }
    } TEST_END();

    TEST_CASE("AI35.5 How Long: A Fight At Equal Strength Is Kept Through The Target's Hit Clip And Ends In A Kill (Without The Batch It Ends At The First Clip, The Enemy Lives); One Below The Enemy's Is Called Off At The Look Before An Ant Is Taken Or Ordered; One That Falls Below Ends At The Next Look")
    {
        // (a) kept: three workers (the struck one at 9 hit points) against one enemy worker that does not strike: the force is the stronger, the clip does not end the fight, the enemy dies
        for (const bool batch : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, 357);
            sim.set_player_eggs(0, 5);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{23, 22});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 22});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard, batch)), 4, 4);
            rig.run(12);
            sim.get_unit(victim).hp = 9;
            rig.run(900);
            const FightTask& fight = rig.as<StandardBot>().fight();
            if (batch) {
                ASSERT_TRUE(fight.clip_waits() > 0u);
                ASSERT_FALSE(alive(sim, enemy));
                ASSERT_EQ(fight.fights(), 0u);
            } else {
                ASSERT_EQ(fight.clip_waits(), 0u);
                ASSERT_TRUE(alive(sim, enemy));
            }
        }
        // (b) the boundary of the rule at 100 percent (set by hand: Hard's own number is 60, see (b2)): 29 hit points of three ants (the struck one at 9) against 29 of three enemy workers is kept, against 30 it
        // is called off at the first look, with no order and no ant taken
        for (const unsigned enemy_hp_sum : {29u, 30u}) {
            sim::SimulationEngine sim;
            empty_field(sim, 358);
            sim.set_player_eggs(0, 5);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{23, 22});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 22});
            const std::array<TileCoord, 3> spots = {TileCoord{22, 18}, TileCoord{23, 18}, TileCoord{21, 18}};
            for (size_t i = 0; i < 3; ++i) {
                const uint32_t e = sim.spawn_unit(1, sim::AntType::Worker, spots[i]);
                sim.get_unit(e).hp = static_cast<uint8_t>(i == 0 ? enemy_hp_sum - 20u : 10u);
            }
            LevelPlan plan = defence_plan(Level::Hard);
            plan.defend_keep_percent = 100;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(12);
            sim.get_unit(victim).hp = 9;
            const uint64_t blow = sim.current_tick();
            rig.run(12);
            const FightTask& fight = rig.as<StandardBot>().fight();
            if (enemy_hp_sum == 29u) {
                ASSERT_EQ(fight.fights(), 1u);
                ASSERT_FALSE(proposed_since(rig, CommandType::GroupAttack, blow).empty());
            } else {
                ASSERT_EQ(fight.fights(), 0u);
                ASSERT_TRUE(fight.fights_started() >= 1u);                                                 // (it began: the look saw the blow)
                ASSERT_TRUE(proposed_since(rig, CommandType::GroupAttack, blow).empty());
                ASSERT_EQ(rig.as<StandardBot>().ledger().count(StandardBot::kFight), 0u);
            }
        }
        // (b2) the boundary at Hard's own 60 percent: three ants (29 hit points, strength 87) against six enemy workers that have 24 hit points between them (strength 144, 60 percent of it is 86.4: kept) or 25
        // (150, 90: called off at the first look, with no order and no ant taken); the six are all that the bot counts, and it has no other ant to send
        for (const unsigned enemy_hp_sum : {24u, 25u}) {
            sim::SimulationEngine sim;
            empty_field(sim, 362);
            sim.set_player_eggs(0, 5);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{23, 22});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 22});
            for (unsigned i = 0; i < 6; ++i) {
                const uint32_t e = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21 + static_cast<int32_t>(i % 3), 18 - static_cast<int32_t>(i / 3)});
                sim.get_unit(e).hp = static_cast<uint8_t>(i == 0 ? enemy_hp_sum - 20u : 4u);
            }
            ASSERT_EQ(plan_for(Level::Hard).defend_keep_percent, 60u);
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard)), 4, 4);
            rig.run(12);
            sim.get_unit(victim).hp = 9;
            const uint64_t blow = sim.current_tick();
            rig.run(12);
            const FightTask& fight = rig.as<StandardBot>().fight();
            if (enemy_hp_sum == 24u) {
                ASSERT_EQ(fight.fights(), 1u);
                ASSERT_FALSE(proposed_since(rig, CommandType::GroupAttack, blow).empty());
            } else {
                ASSERT_EQ(fight.fights(), 0u);
                ASSERT_TRUE(fight.fights_started() >= 1u);
                ASSERT_TRUE(proposed_since(rig, CommandType::GroupAttack, blow).empty());
                ASSERT_EQ(rig.as<StandardBot>().ledger().count(StandardBot::kFight), 0u);
            }
        }
        // (c) a force that falls below the enemy's during the fight ends it at the next look: four enemy workers join the one that the force was beating
        {
            sim::SimulationEngine sim;
            empty_field(sim, 359);
            sim.set_player_eggs(0, 5);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{23, 22});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 22});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard)), 4, 4);
            rig.run(12);
            sim.get_unit(victim).hp = 9;
            rig.run(24);
            ASSERT_EQ(rig.as<StandardBot>().fight().fights(), 1u);
            for (const TileCoord t : {TileCoord{22, 17}, TileCoord{23, 17}, TileCoord{21, 17}, TileCoord{20, 17}}) sim.spawn_unit(1, sim::AntType::Worker, t);
            const uint64_t joined = sim.current_tick();
            rig.run(5);                                                                                     // (the look interval is 4)
            ASSERT_EQ(rig.as<StandardBot>().fight().fights(), 0u);
            rig.run(60);
            ASSERT_TRUE(proposed_since(rig, CommandType::GroupAttack, joined + 5).empty());
        }
    } TEST_END();

    TEST_CASE("AI35.6 Medium And Easy As Shipped Are As Before: The Same Counters, The Same Commands And The Same State Hash On A Fixed Scene (A Thief, A Fire Ant, A Bomber And Three Workers Against Three Enemy Workers) Whatever The Numbers Of The Batch Say, And With The Batch Taken Out; The Shipped Plans Of Every Level Pin The Batch")
    {
        for (const Level level : {Level::Medium, Level::Easy, Level::Hard}) {
            const LevelPlan p = plan_for(level);
            ASSERT_EQ(p.defend_all_types, level == Level::Hard);
            ASSERT_EQ(p.victim_answers, level == Level::Hard);
            ASSERT_EQ(p.defend_by_strength, level == Level::Hard);
            ASSERT_EQ(p.defend_radius, 5);
            ASSERT_EQ(p.defend_extra, 1u);
            ASSERT_EQ(p.defend_keep_percent, level == Level::Medium ? 120u : level == Level::Hard ? 60u : 100u);
            ASSERT_EQ(p.defend_max, level == Level::Medium ? 3u : 5u);
            ASSERT_EQ(p.defend_reach, level == Level::Medium ? 8 : 10);
            LevelPlan off = p;
            without_defence_batch(off);
            ASSERT_FALSE(off.defend_all_types || off.victim_answers || off.defend_by_strength);
            const LevelPlan none;                                                                           // (a plan made by hand has none of it)
            ASSERT_FALSE(none.defend_all_types || none.victim_answers || none.defend_by_strength);
        }
        struct Outcome {
            uint32_t started, orders, clip_waits, escapes, shunned;
            size_t commands;
            uint64_t hash;
            bool same_counters(const Outcome& o) const {
                return started == o.started && orders == o.orders && clip_waits == o.clip_waits && escapes == o.escapes && shunned == o.shunned && commands == o.commands;
            }
            bool operator==(const Outcome& o) const { return same_counters(o) && hash == o.hash; }
        };
        const auto play = [](const LevelPlan& plan) {
            sim::SimulationEngine sim;
            empty_field(sim, 360);
            sim.set_player_eggs(0, 5);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            int32_t row = 21;
            for (const sim::AntType type : {sim::AntType::Thief, sim::AntType::Fire, sim::AntType::Bomber}) sim.spawn_unit(0, type, TileCoord{24, row++});
            for (int i = 0; i < 2; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{20 + i, 24});
            std::vector<uint32_t> enemies;
            for (int i = 0; i < 3; ++i) enemies.push_back(sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21 + i, 17}));
            Rig rig(sim, 0, plan.level, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(3);
            for (int t = 0; t < 500; ++t) {
                for (const uint32_t e : enemies) keep_attacking(sim, 1, e, victim);
                rig.tick();
            }
            const FightTask& f = rig.as<StandardBot>().fight();
            return Outcome{f.fights_started(), f.attacks_ordered(), f.clip_waits(), f.escapes(), f.shunned_count(), rig.proposed.size(), sim.state_hash().total};
        };
        for (const Level level : {Level::Medium, Level::Easy}) {
            const Outcome shipped = play(defence_plan(level));
            // the counters of the older rule on this scene (taken with the batch out of the plan; the matches of the bot before the batch end on the same state hashes): Medium 7 fights, 15 orders, no wait
            // through a hit clip, nobody who escapes or is shunned, 15 commands; Easy 6 fights and the rest the same. A change of the fight task that moves them on purpose moves these numbers
            const Outcome older{level == Level::Medium ? 7u : 6u, 15u, 0u, 0u, 0u, 15u, 0u};
            ASSERT_TRUE(shipped.same_counters(older));
            LevelPlan odd = defence_plan(level);                                                            // the numbers of the batch turned to extremes: with the flags off they change nothing
            odd.defend_keep_percent = 1000;
            odd.defend_radius = 1;
            odd.defend_extra = 9;
            odd.defend_max = 1;
            odd.defend_reach = 1;
            ASSERT_TRUE(shipped == play(odd));
            LevelPlan off = defence_plan(level);
            without_defence_batch(off);
            ASSERT_TRUE(shipped == play(off));
        }
        // and a force that is the stronger (three workers, the struck one hurt, against one enemy worker that does not strike): without the batch the fight ends at the first hit clip and the enemy lives, however the
        // numbers of the batch are set (the strength rule is the flag's, not the numbers')
        for (const Level level : {Level::Medium, Level::Easy}) {
            for (const int variant : {0, 1}) {
                LevelPlan plan = defence_plan(level);
                if (variant == 1) {
                    plan.defend_keep_percent = 1;
                    plan.defend_max = 9;
                    plan.defend_reach = 99;
                    plan.defend_extra = 0;
                }
                sim::SimulationEngine sim;
                empty_field(sim, 361);
                sim.set_player_eggs(0, 5);
                const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
                sim.spawn_unit(0, sim::AntType::Worker, TileCoord{23, 22});
                sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 22});
                const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
                Rig rig(sim, 0, level, std::make_unique<StandardBot>(plan), 4, 4);
                rig.run(12);
                sim.get_unit(victim).hp = 9;
                rig.run(900);
                ASSERT_TRUE(rig.as<StandardBot>().fight().fights_started() >= 1u);
                ASSERT_EQ(rig.as<StandardBot>().fight().clip_waits(), 0u);
                ASSERT_TRUE(alive(sim, enemy));
            }
        }
        // the same scene at Hard answers differently: the batch is what changes it
        const Outcome with = play(defence_plan(Level::Hard));
        const Outcome without = play(defence_plan(Level::Hard, false));
        ASSERT_FALSE(with == without);
    } TEST_END();

    TEST_CASE("AI35.7 The Edges: A Fight Whose Target Nobody Hurts Any More Ends 5 Times The Linger Time After The Last Blow, Not Before; With The Walk Check On The Ants Across A Channel Are Not Taken; An Enemy That Carries Food Is No Fighter For The Number Of Defenders; Victims Beyond The Number Wanted Wait And Are Forgotten; A Thief Near The Raid Tile Of The Own Hill Or Of The Ally's May Answer; The Guard Stance Asks One More; The Strongest Enemy Ants Are Weighed, Up To Two More Than Are Wanted")
    {
        // (a) the silence rule: the target is never seen hurt (its hit points are put back after every tick, so that no blow of the defenders shows on the view), so the last blow is the one on the struck ant,
        // and the fight ends 5 x fight_linger_ticks after the look that saw it, not before. The blows throw the target away from the defenders: the leash is made too long to end the fight first
        {
            sim::SimulationEngine sim;
            empty_field(sim, 363);
            sim.set_player_eggs(0, 5);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 20});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{23, 22});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 22});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
            LevelPlan plan = defence_plan(Level::Hard);
            ASSERT_EQ(plan.fight_linger_ticks, 60u);
            plan.leash_tiles = 60;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.after_sim_tick = [&]() { sim.get_unit(enemy).hp = 10; };
            rig.run(12);
            sim.get_unit(victim).hp = 9;
            const uint64_t blow = sim.current_tick();
            uint64_t ended = 0;
            for (int t = 0; t < 500; ++t) {
                rig.tick();
                const FightTask& fight = rig.as<StandardBot>().fight();
                if (ended == 0 && fight.fights_started() >= 1u && fight.fights() == 0) ended = sim.current_tick();
            }
            ASSERT_TRUE(ended != 0u);
            ASSERT_TRUE(ended > blow + 5 * plan.fight_linger_ticks);                                          // (not before)
            ASSERT_TRUE(ended <= blow + 5 * plan.fight_linger_ticks + 8);                                     // (a look after the blow, a look after the silence: a few ticks)
        }
        // (b) the walk check: the shipped plan has reach_fights on (defence_plan switches it off for the other cases): ants on the other shore of a channel are not taken, with it off they are
        for (const bool reach : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, 364);
            sim.set_player_eggs(0, 5);
            for (int y = 0; y < 60; ++y) {
                for (int x = 25; x <= 27; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            }
            const uint32_t hit = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 30});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{20, 32});
            std::vector<uint32_t> across;
            for (int i = 0; i < 3; ++i) across.push_back(sim.spawn_unit(0, sim::AntType::Worker, TileCoord{30 + i, 30}));             // on the other shore, nearer to the enemy than the ants of this one
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21, 30});
            LevelPlan plan = defence_plan(Level::Hard);
            plan.reach_fights = reach;
            plan.reach_guard = reach;                                    // (the guard of AI48 is the same walk check at the end of the look)
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(3);
            Seen seen;
            for (int t = 0; t < 120; ++t) {
                keep_attacking(sim, 1, enemy, hit);
                rig.tick();
                watch_fight(rig, enemy, seen);
            }
            size_t from_across = 0;
            for (const Command* c : proposed_since(rig, CommandType::GroupAttack, 0)) {
                for (const uint32_t a : across) from_across += names(*c, a) ? 1u : 0u;
            }
            ASSERT_TRUE(seen.ever.count(hit) != 0);                                                           // (the ants of this shore answer)
            if (reach) {
                ASSERT_EQ(from_across, 0u);
                ASSERT_TRUE(seen.ever.count(across[0]) == 0 && seen.ever.count(across[1]) == 0 && seen.ever.count(across[2]) == 0);
            } else {
                ASSERT_TRUE(from_across >= 1u);
            }
        }
        // (c) an enemy that carries food is no fighter: next to the target it is not counted, for the number of defenders or for the strength that is weighed
        for (const bool carrying : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, 365);
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 24});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
            for (int i = 0; i < 2; ++i) {
                const uint32_t e = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21 + 2 * i, 17});
                sim.get_unit(e).holding = carrying ? 1 : 0;
                sim.get_unit(e).carried_points = carrying ? 20 : 0;
            }
            const MapInfo map(sim);
            const BotView view = BotView::build(sim, 0, &map);
            const LevelPlan plan = defence_plan(Level::Hard);
            const DefenceFrame frame = defence_frame(view, plan, TileCoord{22, 18}, false);
            ASSERT_EQ(frame.theirs.n, carrying ? 1u : 3u);
            ASSERT_EQ(frame.wanted, carrying ? 3u : 4u);
            ASSERT_EQ(enemy_strength(view, TileCoord{22, 18}, plan.defend_radius, 0, 99).n, carrying ? 1u : 3u);
        }
        // (d) four ants are struck at once by one enemy worker: the level's three answer (the struck ants first); the fourth waits, and it is forgotten: when a defender leaves, the Combat Ant that stands
        // by takes the place (a Combat Ant first, as for any ant), not the fourth
        {
            sim::SimulationEngine sim;
            empty_field(sim, 366);
            sim.set_player_eggs(0, 5);
            std::vector<uint32_t> struck;
            for (const TileCoord t : {TileCoord{20, 18}, TileCoord{24, 18}, TileCoord{22, 20}, TileCoord{22, 16}}) struck.push_back(sim.spawn_unit(0, sim::AntType::Worker, t));       // (round the enemy, two tiles from it)
            const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{22, 25});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{22, 18});
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(defence_plan(Level::Hard)), 4, 4);
            rig.run(12);
            for (const uint32_t a : struck) sim.get_unit(a).hp = 9;
            Seen seen;
            for (int t = 0; t < 4; ++t) {                                                                    // (before the first blow: the ants are on their way)
                rig.tick();
                watch_fight(rig, enemy, seen);
            }
            ASSERT_EQ(seen.most, 3u);
            ASSERT_TRUE(seen.ever.count(combat) == 0);
            uint32_t waiting = 0;
            uint32_t answering = 0;
            for (const uint32_t a : struck) {
                if (seen.ever.count(a) == 0) waiting = a;
                else answering = a;
            }
            ASSERT_TRUE(waiting != 0u && answering != 0u);
            ASSERT_TRUE(alive(sim, enemy));
            sim.get_unit(answering).holding = 1;                                                              // (one of the three picks up food: it leaves the fight, a place is free)
            sim.get_unit(answering).carried_points = 20;
            for (int t = 0; t < 8; ++t) {
                rig.tick();
                watch_fight(rig, enemy, seen);
            }
            ASSERT_TRUE(seen.ever.count(combat) != 0);
            ASSERT_TRUE(seen.ever.count(waiting) == 0);
        }
        // (e) the numbers: the level's defenders (one more in the last minute of a leader that guards); by strength as many as the enemy has and one more, at most 5; and the strongest enemy ants that are
        // weighed are up to two more than are wanted (six enemy ants, five wanted: all six; nine: seven)
        {
            const LevelPlan hard = plan_for(Level::Hard);
            ASSERT_EQ(defence_wanted(hard, 1, false), 3u);
            ASSERT_EQ(defence_wanted(hard, 1, true), 4u);
            ASSERT_EQ(defence_wanted(hard, 3, false), 4u);
            ASSERT_EQ(defence_wanted(hard, 3, true), 4u);
            ASSERT_EQ(defence_wanted(hard, 9, true), 5u);
            LevelPlan level_only = hard;
            level_only.defend_by_strength = false;
            ASSERT_EQ(defence_wanted(level_only, 9, false), 3u);
            ASSERT_EQ(defence_wanted(level_only, 9, true), 4u);
            for (const size_t enemies : {size_t{6}, size_t{9}}) {
                sim::SimulationEngine sim;
                empty_field(sim, 367);
                sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 26});
                for (size_t i = 0; i < enemies; ++i) sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21 + static_cast<int32_t>(i % 3), 17 - static_cast<int32_t>(i / 3)});
                const MapInfo map(sim);
                const BotView view = BotView::build(sim, 0, &map);
                const DefenceFrame frame = defence_frame(view, hard, TileCoord{22, 17}, false);
                ASSERT_EQ(frame.wanted, 5u);
                ASSERT_EQ(frame.theirs.n, enemies == 6 ? 6u : 7u);
            }
        }
        // (f) the raid tile: a Thief of the raid task is about to raid only near the raid tile of the hill of an enemy; near that of the own hill, or of the ally's, it may answer
        for (const bool allied : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim, 368);
            if (allied) sim.form_alliance(0, 1);
            const MapInfo map(sim);
            const uint32_t at_foe = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{50, 9});                  // 3 tiles from the raid tile of the hill of seat 1
            const uint32_t at_home = sim.spawn_unit(0, sim::AntType::Thief, map.hill(0).raid);
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{50, 20});
            const BotView view = BotView::build(sim, 0, &map);
            ASSERT_EQ(view.ally(), allied ? 1 : sim::ALLIANCE_NONE);
            ASSERT_TRUE(view_of(view, at_foe) != nullptr && view_of(view, at_foe)->tile.chebyshev_dist(map.hill(1).raid) <= 6);
            ASSERT_TRUE(view_of(view, at_home) != nullptr && view_of(view, at_home)->tile.chebyshev_dist(map.hill(0).raid) <= 6);
            AntLedger ledger;
            ledger.set_rank(StandardBot::kFight, 5);
            ledger.set_rank(StandardBot::kRaids, 3);
            ASSERT_TRUE(ledger.claim(at_foe, StandardBot::kRaids));
            ASSERT_TRUE(ledger.claim(at_home, StandardBot::kRaids));
            const Tactics tactics;
            ASSERT_TRUE(can_defend(view, *view_of(view, at_home), tactics, ledger, map));
            ASSERT_EQ(can_defend(view, *view_of(view, at_foe), tactics, ledger, map), allied);
        }
    } TEST_END();

    TEST_CASE("AI35.8 The Intruder Tally Counts An Enemy Fire Ant In A Base As One Intrusion With Its Ticks And Its Death There As A Kill; A Worker, An Own Fire Ant And A Fire Ant Far Away Are None") {
        sim::SimulationEngine sim;
        empty_field(sim, 35);
        const TileCoord hill = kFightHills[1];
        const uint32_t intruder = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{hill.x + 5, hill.y + 2});      // in front of seat 1's thief hole
        sim.spawn_unit(2, sim::AntType::Worker, TileCoord{hill.x + 6, hill.y + 1});                              // a worker in the base: no intruder
        sim.spawn_unit(1, sim::AntType::Fire, TileCoord{hill.x + 5, hill.y + 3});                                // the owner's own Fire Ant
        sim.spawn_unit(3, sim::AntType::Bomber, TileCoord{30, 30});                                              // far from every base
        IntruderTally tally;
        for (int t = 0; t < 200; ++t) {
            tick_all(sim, 1);
            tally.scan(sim);
        }
        ASSERT_EQ(tally.seat(1).intrusions, 1u);
        ASSERT_TRUE(tally.seat(1).intruder_ticks >= 190 && tally.seat(1).intruder_ticks <= 200);
        ASSERT_EQ(tally.seat(1).intruder_kills, 0u);
        for (uint8_t s : {uint8_t{0}, uint8_t{2}, uint8_t{3}}) ASSERT_EQ(tally.seat(s).intrusions, 0u);
        sim.kill_unit(intruder);
        for (int t = 0; t < 40; ++t) {
            tick_all(sim, 1);
            tally.scan(sim);
        }
        ASSERT_EQ(tally.seat(1).intrusions, 1u);
        ASSERT_EQ(tally.seat(1).intruder_kills, 1u);
    } TEST_END();

    TEST_CASE("AI35.9 Who Is An Intruder (intruder_post): An Enemy Bomber That Plants A Bomb Or A Fire Ant That Puts Out A Wall Within 2 Tiles Of The Own Thief Hole Or Gate Ring, An Enemy Fire Ant That Stands On A Tile Of The Hole; Not One 3 Tiles Away, Not An Own Ant, Not A Thief That Stands On The Ring, Not The Ring With hole_only") {
        sim::SimulationEngine sim;
        empty_field(sim, 359);
        const TileCoord h = kFightHills[0];
        const uint32_t planter = sim.spawn_unit(1, sim::AntType::Bomber, TileCoord{h.x + 6, h.y + 2});           // 2 tiles east of the middle tile of the hole
        const uint32_t far_planter = sim.spawn_unit(1, sim::AntType::Bomber, TileCoord{h.x + 7, h.y + 2});       // 3 tiles east of the hole
        const uint32_t stander = sim.spawn_unit(2, sim::AntType::Fire, TileCoord{h.x + 4, h.y + 3});             // on the last tile of the hole
        const uint32_t passer = sim.spawn_unit(2, sim::AntType::Thief, TileCoord{h.x + 2, h.y - 2});             // a Thief that stands on the ring: the thief guard's, not an intruder
        const uint32_t own = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{h.x + 5, h.y + 1});
        const uint32_t ring_fire = sim.spawn_unit(3, sim::AntType::Fire, TileCoord{h.x + 1, h.y - 3});           // next to the ring round the gate
        sim.get_unit(planter).state = sim::UnitState::PlantingBomb;
        sim.get_unit(far_planter).state = sim::UnitState::PlantingBomb;
        sim.get_unit(own).state = sim::UnitState::ExtinguishingFire;
        sim.get_unit(ring_fire).state = sim::UnitState::ExtinguishingFire;
        const MapInfo map(sim);
        const HillInfo& hill = map.hill(0);
        ASSERT_TRUE(hill.present);
        const BotView view = BotView::build(sim, 0, &map);
        const auto post = [&](uint32_t id, bool hole_only) {
            for (const AntView& a : view.others()) {
                if (a.id == id) return intruder_post(view, hill, a, hole_only);
            }
            for (const AntView& a : view.mine()) {
                if (a.id == id) return intruder_post(view, hill, a, hole_only);
            }
            return TileCoord{-2, -2};
        };
        ASSERT_EQ(post(planter, false).x, h.x + 4);
        ASSERT_EQ(post(planter, true).x, h.x + 4);
        ASSERT_EQ(post(far_planter, false).x, -1);
        const TileCoord on = post(stander, true);
        ASSERT_TRUE(on.x == h.x + 4 && on.y == h.y + 3);
        ASSERT_EQ(post(own, false).x, -1);
        ASSERT_EQ(post(passer, false).x, -1);
        ASSERT_TRUE(post(ring_fire, false).y == h.y - 2);
        ASSERT_EQ(post(ring_fire, true).x, -1);
    } TEST_END();

    TEST_CASE("AI35.10 An Enemy Fire Ant That Puts Out The Walls Of The Thief Hole Is Fought At Every Level, Easy Included: A Fight Of An Intruder Begins, The Own Fire Ant (The Keeper Of The Walls) Is Among The Ants Sent At It, And It Is Struck") {
        for (const Level level : {Level::Easy, Level::Medium, Level::Hard}) {
            sim::SimulationEngine sim;
            empty_field(sim, 360);
            const TileCoord h = kFightHills[0];
            const std::array<TileCoord, 3> hole = {TileCoord{h.x + 4, h.y + 1}, TileCoord{h.x + 4, h.y + 2}, TileCoord{h.x + 4, h.y + 3}};
            for (const TileCoord& t : hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 0);
            const uint32_t keeper = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{h.x + 2, h.y + 7});
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 9});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{h.x + 5, h.y + 2});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{40, 40});
            Rig rig(sim, 0, level, std::make_unique<StandardBot>(plan_for(level)), 4, 4);
            rig.run(3);
            const uint16_t hp0 = sim.get_unit(enemy).hp;
            for (int t = 0; t < 300; ++t) {
                if (alive(sim, enemy) && sim.current_tick() % 10 == 0) {                                        // the doser: put out the next wall that stands, whenever it is free
                    const sim::AntSnapshot* e = snapshot_of(sim, enemy);
                    if (e != nullptr && (e->state == sim::UnitState::Idle || e->state == sim::UnitState::GuardIdle)) {
                        for (const TileCoord& w : hole) {
                            if (!sim.grid().has_fire_at(w)) continue;
                            sim.apply_command(command_of(CommandType::GroupSpecial, 1, {enemy}, w.x, w.y));
                            break;
                        }
                    }
                }
                rig.tick();
            }
            ASSERT_TRUE(rig.as<StandardBot>().fight().intruder_fights() >= 1u);
            size_t keeper_orders = 0;
            for (const Command* c : proposed_since(rig, CommandType::GroupAttack, 0)) keeper_orders += names(*c, keeper) ? 1u : 0u;
            ASSERT_TRUE(keeper_orders >= 1u);
            ASSERT_TRUE(!alive(sim, enemy) || sim.get_unit(enemy).hp < hp0);
        }
    } TEST_END();

    TEST_CASE("AI35.11 An Enemy Fire Ant That Fires The Gate In Is Still Fought After The Walls Of The Ring Go Out: It Is Struck After The Walls Are Gone") {
        for (const Level level : {Level::Easy, Level::Hard}) {
            sim::SimulationEngine sim;
            empty_field(sim, 361);
            const TileCoord h = kFightHills[0];
            const TileCoord ring{h.x + 1, h.y - 2};
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{h.x + 6, h.y + 6});
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 1});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{ring.x, ring.y - 1});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{40, 40});
            Rig rig(sim, 0, level, std::make_unique<StandardBot>(plan_for(level)), 4, 4);
            rig.run(3);
            sim.apply_command(command_of(CommandType::GroupSpecial, 1, {enemy}, ring.x, ring.y));
            uint64_t cleared = 0;
            uint16_t hp_at_clear = 0;
            for (int t = 0; t < 400; ++t) {
                rig.tick();
                if (cleared == 0 && rig.as<StandardBot>().fight().intruder_fights() >= 1u && sim.grid().has_fire_at(ring) && alive(sim, enemy)) {
                    sim.grid_mut().clear_firewall(static_cast<uint32_t>(ring.x), static_cast<uint32_t>(ring.y));   // (the walls go out: the counters, or the burn-out)
                    cleared = sim.current_tick();
                    hp_at_clear = sim.get_unit(enemy).hp;
                }
            }
            ASSERT_TRUE(cleared != 0);
            ASSERT_TRUE(!alive(sim, enemy) || sim.get_unit(enemy).hp < hp_at_clear);
        }
    } TEST_END();

    TEST_CASE("AI35.12 An Intruder Is Chased Out Of The Base And No Further: An Enemy Bomber Plants A Bomb On The Ring Round The Gate And Walks Away; It Is Pursued While It Is In The Base, Walking Or Not, And No Strike Order Is Given At A Look That Sees It Outside The Base, Where The Fight Has Ended") {
        for (const Level level : {Level::Easy, Level::Hard}) {
            sim::SimulationEngine sim;
            empty_field(sim, 362);
            const TileCoord h = kFightHills[0];
            const std::array<TileCoord, 2> spots = {TileCoord{h.x + 3, h.y - 2}, TileCoord{h.x - 1, h.y - 2}};
            const TileCoord away{h.x + 3 + kBaseTiles + 12, h.y + 20};                                       // well outside the base
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 1});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Bomber, TileCoord{h.x + 3, h.y - 4});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{40, 40});
            const MapInfo map(sim);
            const HillInfo& hill = map.hill(0);
            LevelPlan plan = defence_plan(level);
            plan.raider_hunt = false;                                                                             // (the subject is the fight of the intruder: no other hunt goes after the Bomber)
            plan.fire_defence = false;
            Rig rig(sim, 0, level, std::make_unique<StandardBot>(plan), level == Level::Easy ? 0u : 4u, 4);
            rig.run(3);
            size_t planted = 0;
            bool sent_away = false;
            size_t in_base_strikes = 0;                                                                           // strike orders at a look that saw it in the base
            size_t outside = 0;                                                                                   // ... and at one that saw it outside the base
            bool fought = false;
            uint64_t left_at = 0;
            for (int t = 0; t < 1500 && alive(sim, enemy); ++t) {
                const sim::AntSnapshot* e = snapshot_of(sim, enemy);
                const bool free = e != nullptr && (e->state == sim::UnitState::Idle || e->state == sim::UnitState::GuardIdle) && sim.current_tick() % 5 == 0;
                if (!sent_away && free && rig.as<StandardBot>().fight().intruder_fights() >= 1u) {
                    sim.apply_command(command_of(CommandType::GroupMove, 1, {enemy}, away.x, away.y));          // it walks away through the base
                    sent_away = true;
                } else if (!sent_away && free) {
                    const TileCoord spot = spots[planted++ % 2];
                    sim.apply_command(command_of(CommandType::GroupSpecial, 1, {enemy}, spot.x, spot.y));        // it plants bombs on the ring until the bot sees it
                }
                const size_t before = rig.proposed.size();
                rig.tick();
                fought = fought || rig.as<StandardBot>().fight().hunting(enemy);
                if (rig.looks.empty() || rig.looks.back() != sim.current_tick()) continue;
                const BotView view = BotView::build(sim, 0, &map);
                const AntView* seen = nullptr;
                for (const AntView& a : view.others()) seen = a.id == enemy ? &a : seen;
                if (seen == nullptr) continue;
                const bool in = in_base(hill, seen->tile);
                if (!in && left_at == 0) left_at = sim.current_tick();
                for (size_t k = before; k < rig.proposed.size(); ++k) {
                    if (rig.proposed[k].second.type != CommandType::GroupAttack) continue;
                    in_base_strikes += in ? 1u : 0u;
                    outside += in ? 0u : 1u;
                }
            }
            ASSERT_TRUE(fought && sent_away);
            ASSERT_TRUE(!alive(sim, enemy) || left_at != 0);                                                     // (the premise: it left the base, or died in it)
            ASSERT_TRUE(in_base_strikes >= 1u);
            ASSERT_EQ(outside, 0u);
            if (alive(sim, enemy)) ASSERT_TRUE(!rig.as<StandardBot>().fight().hunting(enemy));
        }
    } TEST_END();

    TEST_CASE("AI35.13 No Free Hit: The Keeper Does Not Light The Walls Of The Hole While The Enemy Fire Ant That Put One Out Is In The Base (It Lights Them Once The Ant Is Gone; One That Only Passes Holds Nothing), Lights Them With A Thief About To Raid Unless An Enemy Stands Next To The Tile; The Fight Of An Intruder Is Called Off When The Enemy Ants Round It Outweigh The Force, And A Target With One Hit Point Alone Is Finished") {
        const TileCoord h = kFightHills[0];
        const std::array<TileCoord, 3> hole = {TileCoord{h.x + 4, h.y + 1}, TileCoord{h.x + 4, h.y + 2}, TileCoord{h.x + 4, h.y + 3}};
        const auto lights_at_hole = [&](const Rig& rig) {
            size_t n = 0;
            for (const auto& e : rig.proposed) {
                if (e.second.type != CommandType::GroupSpecial) continue;
                for (const TileCoord& t : hole) n += e.second.tile_x == t.x && e.second.tile_y == t.y ? 1u : 0u;
            }
            return n;
        };
        // (a) a Thief in sight far off (the walls are wanted). An enemy Fire Ant puts out a wall of the hole and stays in the base: no wall is lit while it is there (the old rule lights them at once);
        //     with the Fire Ant gone, they are. One that only passes through the base holds nothing
        for (const bool intruders : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, 363);
            for (const TileCoord& t : hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 0);
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{h.x + 2, h.y + 7});
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 9});
            sim.spawn_unit(1, sim::AntType::Thief, TileCoord{h.x + 12, h.y + 12});
            const uint32_t fire = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{h.x + 5, h.y + 2});
            for (int i = 0; i < 3; ++i) sim.spawn_unit(1, sim::AntType::Combat, TileCoord{h.x + 7, h.y + 1 + i});      // (its guard: the fight is called off on the odds, the Fire Ant stays)
            LevelPlan plan = plan_as_was(Level::Hard);
            without_thief_batch(plan);
            plan.r4_tactics = false;  // Test intruder holds independently of the pursuit leash.
            plan.intruder_defence = intruders;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(3);
            sim.apply_command(command_of(CommandType::GroupSpecial, 1, {fire}, hole[1].x, hole[1].y));
            rig.run(300);
            ASSERT_TRUE(rig.as<StandardBot>().tactics().wall_demand);                                           // (the premise: the walls are wanted)
            ASSERT_TRUE(alive(sim, fire));                                                                       // (its Fire Ant is still in the base)
            ASSERT_EQ(sim.grid().has_fire_at(hole[1]), !intruders);                                              // (the wall that it put out stays out; the old rule lit it again)
            ASSERT_EQ(lights_at_hole(rig) >= 1u, !intruders);
            sim.kill_unit(fire);
            rig.run(300);
            ASSERT_TRUE(lights_at_hole(rig) >= 1u);
        }
        {   // an enemy Fire Ant that stands in the base and never touched the walls holds nothing
            sim::SimulationEngine sim;
            empty_field(sim, 366);
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{h.x + 2, h.y + 7});
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 9});
            sim.spawn_unit(1, sim::AntType::Thief, TileCoord{h.x + 12, h.y + 12});
            sim.spawn_unit(1, sim::AntType::Fire, TileCoord{h.x + 9, h.y - 1});
            LevelPlan plan = plan_as_was(Level::Hard);
            without_thief_batch(plan);
            plan.r4_tactics = false;  // Test intruder holds independently of the pursuit leash.
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(300);
            ASSERT_TRUE(lights_at_hole(rig) >= 1u);
        }
        // (b) the Thief stands six tiles from the raid tile: the walls are lit with the Fire Ant in the base, but not the tile with an enemy Worker next to it
        {
            sim::SimulationEngine sim;
            empty_field(sim, 364);
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{h.x + 2, h.y + 7});
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 9});
            sim.spawn_unit(1, sim::AntType::Thief, TileCoord{h.x + 7, h.y + 8});
            sim.spawn_unit(1, sim::AntType::Fire, TileCoord{h.x + 9, h.y - 1});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{hole[0].x, hole[0].y - 2});                    // two tiles from the first tile of the hole, three from the others
            LevelPlan plan = plan_as_was(Level::Hard);
            without_thief_batch(plan);
            plan.r4_tactics = false;  // Test intruder holds independently of the pursuit leash.
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(200);
            ASSERT_TRUE(lights_at_hole(rig) >= 1u);
            for (const auto& e : rig.proposed) ASSERT_TRUE(!(e.second.type == CommandType::GroupSpecial && e.second.tile_x == hole[0].x && e.second.tile_y == hole[0].y));
        }
        // (c) the odds: an enemy Fire Ant puts out a wall of the hole with three enemy Combat Ants beside it: the fight is called off and the ant left alone; alone with one hit point it is finished
        for (const bool gang : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, 365);
            for (const TileCoord& t : hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 0);
            for (int i = 0; i < 2; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 6 + i, h.y + 6});
            for (int i = 0; i < 2; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{h.x + 2 + i, h.y + 9});
            const uint32_t enemy = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{h.x + 5, h.y + 2});
            if (gang) {
                for (int i = 0; i < 3; ++i) sim.spawn_unit(1, sim::AntType::Combat, TileCoord{h.x + 7, h.y + 1 + i});
            } else {
                sim.get_unit(enemy).hp = 1;
            }
            Rig rig(sim, 0, Level::Medium, std::make_unique<StandardBot>(defence_plan(Level::Medium)), 4, 4);
            rig.run(3);
            sim.apply_command(command_of(CommandType::GroupSpecial, 1, {enemy}, hole[1].x, hole[1].y));
            rig.run(200);
            const FightTask& fight = rig.as<StandardBot>().fight();
            ASSERT_TRUE(fight.intruder_fights() >= 1u);
            if (gang) {
                ASSERT_TRUE(fight.intruder_aborts() >= 1u);
                ASSERT_TRUE(fight.shunned(enemy, sim.current_tick()) || !fight.hunting(enemy));
            } else {
                ASSERT_EQ(fight.intruder_aborts(), 0u);
                ASSERT_TRUE(!alive(sim, enemy));
            }
        }
    } TEST_END();

    TEST_CASE("AI35.14 The Bench Bot Rival (The Standard Bot Of Hard With A Style On Top): The Doser Puts Out The Walls Of The Victim's Hole, The Fire-In Lights The Ring Round The Victim's Gate, The Bunker Bombs The Tiles In Front Of Its Own Hole, The Plain Rival Does None Of It; The Script Takes A Fire Ant Only Beside The Keeper Of Its Walls And Strikes Back When Struck; The Seeds Draw Every Style") {
        using bench::RivalBot;
        const TileCoord own = kFightHills[0];
        const TileCoord foe = kFightHills[1];
        const std::array<TileCoord, 3> foe_hole = {TileCoord{foe.x + 4, foe.y + 1}, TileCoord{foe.x + 4, foe.y + 2}, TileCoord{foe.x + 4, foe.y + 3}};
        const std::array<TileCoord, 3> own_hole = {TileCoord{own.x + 4, own.y + 1}, TileCoord{own.x + 4, own.y + 2}, TileCoord{own.x + 4, own.y + 3}};
        for (const RivalBot::Style style : {RivalBot::Style::Plain, RivalBot::Style::Doser, RivalBot::Style::FireIn, RivalBot::Style::Bunker}) {
            sim::SimulationEngine sim;
            empty_field(sim, 370);
            for (const TileCoord& t : foe_hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
            const uint32_t fire_a = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 6, own.y + 6});
            const uint32_t fire_b = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 7, own.y + 6});
            const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{own.x + 8, own.y + 6});
            for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6 + i, own.y + 8});
            for (int i = 0; i < 2; ++i) sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2 + i, foe.y + 8});
            Rig rig(sim, 0, Level::Hard, std::make_unique<RivalBot>(style), 4, 4);
            rig.run(1200);
            const RivalBot& rival = rig.as<RivalBot>();
            ASSERT_TRUE(rival.style() == style);
            size_t foe_walls = 0, foe_ring = 0, own_bombs = 0;
            for (const TileCoord& t : foe_hole) foe_walls += sim.grid().has_fire_at(t) ? 1u : 0u;
            const MapInfo map(sim);
            for (const TileCoord& t : SabotageTask::ring_of(map.hill(1))) foe_ring += sim.grid().has_fire_at(t) ? 1u : 0u;
            for (const TileCoord& t : own_hole) own_bombs += sim.grid().has_bomb_at(t) ? 1u : 0u;
            const uint32_t ant = rival.script_ant();
            const uint32_t keeper = rival.inner().tactics().wall_keeper;
            switch (style) {
                case RivalBot::Style::Plain:
                    ASSERT_EQ(ant, 0u);
                    ASSERT_EQ(rival.specials(), 0u);
                    break;
                case RivalBot::Style::Doser:
                    ASSERT_TRUE(ant == fire_a || ant == fire_b);
                    ASSERT_TRUE(keeper != ant);
                    ASSERT_EQ(foe_walls, 0u);
                    break;
                case RivalBot::Style::FireIn:
                    ASSERT_TRUE(ant == fire_a || ant == fire_b);
                    ASSERT_TRUE(keeper != ant);
                    ASSERT_TRUE(foe_ring >= 3u);
                    break;
                case RivalBot::Style::Bunker:
                    ASSERT_EQ(ant, bomber);
                    ASSERT_TRUE(own_bombs >= 2u);
                    break;
            }
            if (style != RivalBot::Style::Doser) ASSERT_EQ(foe_walls, 3u);                                    // (only the doser touches the victim's walls)
        }
        // one Fire Ant: the keeper's, the doser takes none
        {
            sim::SimulationEngine sim;
            empty_field(sim, 371);
            for (const TileCoord& t : foe_hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 6, own.y + 6});
            for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6 + i, own.y + 8});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2, foe.y + 8});
            Rig rig(sim, 0, Level::Hard, std::make_unique<RivalBot>(RivalBot::Style::Doser), 4, 4);
            rig.run(600);
            ASSERT_EQ(rig.as<RivalBot>().script_ant(), 0u);
            size_t foe_walls = 0;
            for (const TileCoord& t : foe_hole) foe_walls += sim.grid().has_fire_at(t) ? 1u : 0u;
            ASSERT_EQ(foe_walls, 3u);
        }
        // struck at its work, the doser's Fire Ant strikes back
        {
            sim::SimulationEngine sim;
            empty_field(sim, 372);
            for (const TileCoord& t : foe_hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 6, own.y + 6});
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{foe.x + 7, foe.y + 2});
            for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6 + i, own.y + 8});
            const uint32_t guard = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 7, foe.y + 4});
            Rig rig(sim, 0, Level::Hard, std::make_unique<RivalBot>(RivalBot::Style::Doser), 4, 4);
            rig.run(5);
            const uint32_t ant = rig.as<RivalBot>().script_ant();
            ASSERT_TRUE(ant != 0u);
            for (int t = 0; t < 300 && alive(sim, ant); ++t) {
                keep_attacking(sim, 1, guard, ant);
                rig.tick();
            }
            ASSERT_TRUE(rig.as<RivalBot>().strikes_back() >= 1u);
        }
        // the seeds draw every style
        std::set<int> drawn;
        for (uint64_t seed = 0; seed < 16; ++seed) {
            RivalBot r;
            sim::SimulationEngine sim;
            empty_field(sim, 373);
            const MapInfo map(sim);
            r.start(BotContext{0, Profile{}, seed, &map});
            drawn.insert(static_cast<int>(r.style()));
        }
        ASSERT_EQ(drawn.size(), static_cast<size_t>(RivalBot::kStyles));
    } TEST_END();
}
