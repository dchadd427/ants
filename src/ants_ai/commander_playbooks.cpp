// Phase 18 (#674): adaptive playbooks and the situational Cheerio reserve.
//
// With CommanderParams::playbooks on, every strategy look scores four playbooks from the live map:
//   Eco      keep the Combat Ants on food and contest piles (the Phase 16 economy),
//   Raid     the Phase 17 Combat raid on the score leader,
//   FireBurn a Fire Ant lights walls on the enemy's exit or its busiest food corridor,
//   Cutoff   a Bomber mines the chokepoint that lengthens the enemy's walk to its main food most.
// Each playbook records its own progress. One that makes none for playbook_stall_ticks, or a raid
// that loses two more Combat Ants than it kills, keeps only playbook_pivot_percent of its score
// for a while, so the colony pivots to the next best. The sites come from scan_sites
// (commander_routes.cpp), which refuses any tile that would lengthen our own trips.
//
// Phase 19 (#681): League Run #3 showed lone Fire Ants dying on long walks into enemy ground and
// Bombers leaving the economy too early for marginal cuts. Now
//   - a Fire Ant walks onto the enemy's half only with fire_escort_min Combat Ants within
//     fire_escort_radius, or while no enemy Combat Ant is near its route. The FireBurn playbook
//     casts Escort members that follow the Fire Ant and strike whoever closes in on it, and a Fire
//     Ant left alone in enemy ground with a fighter closing in pulls back to its escort or home;
//   - the Cut-Off playbook waits for cutoff_min_tick, needs a cut worth cutoff_min_gain, never runs
//     while the colony is contested or defending, and a Bomber on its way to the cut aborts home
//     (and the cut waits) when an enemy Combat Ant comes within cutoff_threat_radius.
#include "commander_state.hpp"

#include <algorithm>

namespace ants::ai {

Playbook CommanderBot::playbook() const { return state_ ? state_->book : Playbook::Raid; }

sim::TileCoord CommanderBot::playbook_site() const {
    if (!state_) return {-1, -1};
    if (state_->book == Playbook::FireBurn) return state_->burn;
    if (state_->book == Playbook::Cutoff) return state_->cut;
    return {-1, -1};
}

bool CommanderBot::State::playbooks_on(const BotView& v) const {
    return params.playbooks && v.game_mode() != sim::GameMode::Kills187 && !sealed && !minefield &&
        v.map()->hill(v.seat()).present;
}

void CommanderBot::State::choose_playbook(const BotView& v) {
    const auto count = [&](Type type) {
        return static_cast<int32_t>(std::count_if(v.mine().begin(), v.mine().end(), [type](const AntView& a) { return a.type == type; }));
    };
    const auto hat = [&](Type type) {
        return std::any_of(v.powerups().begin(), v.powerups().end(), [&](const PowerUpView& p) {
            return p.kind == type && !p.standing_ant && v.map()->walking_cost(v.seat(), p.tile) >= 0;
        });
    };
    Tally now;
    now.score = v.score();
    for (const auto& e : v.others()) if (e.team != v.ally() && e.hp) ++now.enemies;
    now.combat = count(Type::Combat);
    now.fire = count(Type::Fire);
    now.bombers = count(Type::Bomber);
    now.fires = stats.enemy_fires;
    now.bombs = stats.cutoff_bombs;
    const auto slot = [](Playbook p) { return static_cast<size_t>(p); };
    if (booked) {
        // Progress of the active playbook since the last look. Recruiting its specialist counts.
        const int32_t kills = std::max(0, tally.enemies - now.enemies);
        const int32_t losses = std::max(0, tally.combat - now.combat);
        bool progress = false;
        switch (book) {
            case Playbook::Eco: progress = now.score > tally.score; break;
            case Playbook::Raid:
                book_kills += kills;
                book_losses += losses;
                progress = kills > 0 || now.combat > tally.combat;
                break;
            case Playbook::FireBurn: progress = now.fires > tally.fires || now.fire > tally.fire; break;
            case Playbook::Cutoff: progress = now.bombs > tally.bombs || now.bombers > tally.bombers; break;
        }
        if (progress) book_progress = v.tick();
        const bool poor = book == Playbook::Raid && book_losses >= book_kills + 2;
        if (poor || v.tick() - book_progress >= params.playbook_stall_ticks) {
            stalled_until[slot(book)] = v.tick() + params.playbook_stall_ticks;
            ++stats.playbook_stalls;
            book_progress = v.tick();
            book_kills = book_losses = 0;
        }
    }
    tally = now;

    const bool fire_hand = params.playbook_fire && (now.fire > 0 || hat(Type::Fire));
    const bool bomb_hand = params.playbook_cutoff && (now.bombers > 0 || hat(Type::Bomber));
    const bool lost = (book == Playbook::FireBurn && burn.x >= 0 && !site_ok(v, burn)) ||
                      (book == Playbook::Cutoff && cut.x >= 0 && !site_ok(v, cut));
    if (!fire_hand && !bomb_hand) sites = Sites{};
    else if (v.tick() >= next_scan || lost) {
        scan_sites(v);
        next_scan = v.tick() + 200;
    }

    std::array<int64_t, 4> score{};
    if (!v.piles().empty()) score[slot(Playbook::Eco)] = params.playbook_eco;
    const auto combat_hats = std::count_if(v.powerups().begin(), v.powerups().end(), [&](const PowerUpView& p) {
        return p.kind == Type::Combat && !p.standing_ant && v.map()->walking_cost(v.seat(), p.tile) >= 0;
    });
    if (now.combat + combat_hats >= 2) {
        int64_t raid_score = params.playbook_raid;
        if (leader < sim::MAX_PLAYERS && v.rows()[leader].score >= static_cast<int32_t>(params.raid_min_loot)) raid_score += 50;
        if (contested) raid_score += 30;
        score[slot(Playbook::Raid)] = raid_score;
    }
    if (fire_hand && sites.burn.x >= 0) {
        // An enemy Fire Ant can put the walls out.
        const bool doused = std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != v.ally() && e.hp && e.type == Type::Fire;
        });
        int64_t fire_score = std::max<int64_t>(0, int64_t{params.playbook_fire} + std::min(100, sites.burn_score / 4) +
            10 * std::min(10, sites.traffic) - (doused ? 60 : 0));
        // Phase 19: a deep site that an enemy Combat Ant guards, without enough Combat Ants of ours to
        // escort the Fire Ant, waits for a clear route, so it is worth half.
        const auto need = static_cast<int64_t>(params.fire_escort_min);
        const int32_t clear = 2 * static_cast<int32_t>(params.fire_escort_radius) + 2;
        if (need && deep(v, sites.burn) && int64_t{now.combat} + combat_hats < need && enemy_fighter_near(v, sites.burn, clear))
            fire_score /= 2;
        score[slot(Playbook::FireBurn)] = fire_score;
    }
    // Phase 19: no Cut-Off in the opening economy, for a marginal cut, after an abort, or while the
    // squad is contesting food or defending the hill.
    const bool cut_time = v.tick() >= params.cutoff_min_tick && v.tick() >= cut_hold_until && !contested && v.tick() >= defend_until;
    if (bomb_hand && sites.cut.x >= 0 && cut_time && sites.cut_gain >= static_cast<int32_t>(params.cutoff_min_gain))
        score[slot(Playbook::Cutoff)] = int64_t{params.playbook_cutoff} + std::min(100, sites.cut_gain / 4);
    for (size_t i = 0; i < score.size(); ++i) {
        if (v.tick() < stalled_until[i]) score[i] = score[i] * params.playbook_pivot_percent / 100;
    }
    // The first maximum wins ties: Eco, Raid, FireBurn, Cutoff.
    const auto best = static_cast<Playbook>(std::max_element(score.begin(), score.end()) - score.begin());
    const bool pivot = !booked || score[slot(book)] == 0 ||
        (best != book && v.tick() - book_since >= params.minimum_hold &&
         100 * score[slot(best)] >= int64_t{params.challenger_lead_percent} * score[slot(book)]);
    if (pivot && (best != book || !booked)) {
        if (booked && best != book) ++stats.playbook_switches;
        book = best;
        book_since = book_progress = v.tick();
        book_kills = book_losses = 0;
    }
    booked = true;
}

void CommanderBot::State::apply_playbook(const BotView& v, Budget& budget) {
    if (!playbooks_on(v)) {
        burn = cut = Tile{-1, -1};
        book = Playbook::Raid;
        return;
    }
    // choose_playbook rescans at once when the last site has burned or been mined.
    choose_playbook(v);
    burn = cut = Tile{-1, -1};
    if (book == Playbook::Raid) return;
    // Phase 17 marched three Combat Ants at the leader. The other playbooks keep them on food
    // unless the squad is already contesting a pile or defending.
    if (plan.goal == ColonyGoal::Raid && !contested) budget.fighters = 0;
    if (plan.goal == ColonyGoal::Breach) return;
    if (book == Playbook::FireBurn && budget.fire == 0 && sites.burn.x >= 0) {
        burn = fire = sites.burn;
        budget.fire = 1;
        // Phase 19: Combat Ants escort the Fire Ant onto the enemy's half.
        if (deep(v, burn)) budget.escorts = params.fire_escort_min;
    }
    if (book == Playbook::Cutoff && budget.bombers == 0 && mine.x < 0 && sites.cut.x >= 0 && v.tick() >= cut_hold_until) {
        cut = mine = sites.cut;
        budget.bombers = 1;
    }
}

bool CommanderBot::State::enemy_fighter_near(const BotView& v, Tile t, int32_t radius) const {
    return std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && e.hp && e.type == Type::Combat && e.tile.chebyshev_dist(t) <= radius;
    });
}

bool CommanderBot::State::deep(const BotView& v, Tile t) const {
    if (t.x < 0 || sites.enemy >= sim::MAX_PLAYERS) return false;
    const auto& home = v.map()->hill(v.seat());
    const auto& their = v.map()->hill(sites.enemy);
    return home.present && their.present && t.chebyshev_dist(their.entrance) < t.chebyshev_dist(home.entrance);
}

size_t CommanderBot::State::escorts_near(const BotView& v, const AntView& a) const {
    const auto radius = static_cast<int32_t>(params.fire_escort_radius);
    return static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
        return o.id != a.id && o.hp && o.type == Type::Combat && o.tile.chebyshev_dist(a.tile) <= radius;
    }));
}

// A Fire Ant may walk to a site on our half at once. On the enemy's half it needs its escort, or a
// route with no enemy Combat Ant near the site or near itself.
bool CommanderBot::State::fire_covered(const BotView& v, const AntView& a, Tile site) const {
    if (!params.fire_escort_min || !deep(v, site)) return true;
    if (escorts_near(v, a) >= params.fire_escort_min) return true;
    const int32_t clear = 2 * static_cast<int32_t>(params.fire_escort_radius) + 2;
    return !enemy_fighter_near(v, site, clear) && !enemy_fighter_near(v, a.tile, clear);
}

// Where a Fire Ant falls back to: its nearest escort, else the hill queue.
CommanderBot::State::Tile CommanderBot::State::fire_fallback(const BotView& v, const AntView& a) const {
    Tile back = queue_of(v);
    int32_t best = 1000000;
    for (const auto& o : v.mine()) {
        const auto it = members.find(o.id);
        if (it == members.end() || it->second.role != Role::Escort || o.tile.chebyshev_dist(a.tile) >= best) continue;
        best = o.tile.chebyshev_dist(a.tile);
        back = o.tile;
    }
    return back;
}

// The Fire Ant waits for its escort: it keeps harvesting on our half, or walks back to the nearest
// escort (else home) when it stands alone in enemy ground.
bool CommanderBot::State::fire_hold(const BotView& v, Orders& out, const AntView& a, Member& m) {
    ++stats.fire_escort_waits;
    m.action = Action::Harvest;
    m.playbook = false;
    m.retry = v.tick() + 30;
    if (!deep(v, a.tile) || !a.idle() || v.has_pending_path(a.id)) return false;
    const Tile back = fire_fallback(v, a);
    if (back.x < 0 || a.tile.chebyshev_dist(back) <= 2) return false;
    Orders walk;
    walk.move({a.id}, back);
    if (!issue(v, out, walk.intents().front())) return false;
    ++stats.fire_retreats;
    m.retry = v.tick() + 60;
    return true;
}

// An Escort follows the playbook's Fire Ant and strikes an enemy that closes in on it.
bool CommanderBot::State::guard_fire(const BotView& v, Orders& out, const AntView& a, Member& m) {
    if (m.recovering || a.holding || a.carried_points) return false;
    const AntView* torch = nullptr;
    for (const auto& o : v.mine()) {
        const auto it = members.find(o.id);
        if (o.type == Type::Fire && it != members.end() && it->second.role == Role::Fire) {
            torch = &o;
            break;
        }
    }
    if (!torch) return false;
    m.action = Action::Harvest;
    const auto radius = static_cast<int32_t>(params.fire_escort_radius);
    const AntView* threat = nullptr;
    int32_t closest = 1000000;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || e.type == Type::Worker || e.tile.chebyshev_dist(torch->tile) > radius + 1) continue;
        if (a.tile.chebyshev_dist(e.tile) < closest) {
            closest = a.tile.chebyshev_dist(e.tile);
            threat = &e;
        }
    }
    if (threat && closest <= radius + 3) {
        Orders strike;
        strike.attack({a.id}, threat->tile, Priority::Urgent, true);
        if (!issue(v, out, strike.intents().front())) return false;
        m.retry = v.tick() + 20;
        return true;
    }
    // Keep within half the escort radius (one tile at least) of the Fire Ant.
    if (a.tile.chebyshev_dist(torch->tile) <= std::max(1, radius / 2)) return false;
    Orders walk;
    walk.move({a.id}, torch->tile);
    if (!issue(v, out, walk.intents().front())) return false;
    m.retry = v.tick() + 20;
    return true;
}

// Every think while a playbook runs: pull a Bomber off its cut, or a lone Fire Ant out of enemy
// ground, as soon as an enemy Combat Ant closes in.
bool CommanderBot::State::playbook_guard(const BotView& v, Orders& out) {
    if (!playbooks_on(v)) return false;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (!a.takes_orders() || a.holding || a.carried_points) continue;
        if (m.role == Role::Bomber && m.action == Action::GoToSite && cut.x >= 0 && m.site == cut) {
            const auto radius = static_cast<int32_t>(params.cutoff_threat_radius);
            if (!enemy_fighter_near(v, a.tile, radius) && !enemy_fighter_near(v, cut, radius)) continue;
            Orders back;
            back.move({a.id}, queue_of(v), Priority::Urgent);
            if (!issue(v, out, back.intents().front())) continue;
            ++stats.cutoff_aborts;
            m.action = Action::Return;
            m.site = Tile{-1, -1};
            cut_hold_until = v.tick() + params.playbook_stall_ticks / 2;
            if (mine == cut) mine = Tile{-1, -1};
            cut = Tile{-1, -1};
            return true;
        }
        if (m.role == Role::Fire && m.playbook && m.action == Action::Ignite && params.fire_escort_min &&
            a.state == sim::UnitState::Walking && deep(v, m.site) && escorts_near(v, a) < params.fire_escort_min &&
            enemy_fighter_near(v, a.tile, static_cast<int32_t>(params.fire_escort_radius) + 2)) {
            m.action = Action::Harvest;
            m.playbook = false;
            Orders walk;
            walk.move({a.id}, fire_fallback(v, a), Priority::Urgent);
            if (!issue(v, out, walk.intents().front())) continue;
            ++stats.fire_retreats;
            m.retry = v.tick() + 60;
            return true;
        }
    }
    return false;
}

// Cheerios left on the map cannot be stolen from the bank, and they are the quickest final bank.
// Hold them while a raid or base threat is near or while the score is tight in the second half.
// Spend them freely when safe: ahead by more than the margin, or far behind.
bool CommanderBot::State::hold_cheerios(const BotView& v) const {
    if (params.cheerio_reserve) return true;
    if (!params.cheerio_situational || v.game_mode() == sim::GameMode::Kills187) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    if (v.tick() < defend_until) return true;
    const int32_t radius = static_cast<int32_t>(params.cheerio_threat_radius);
    if (std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && e.hp && (e.type == Type::Thief || e.type == Type::Combat) &&
            (e.tile.chebyshev_dist(home.raid) <= radius || e.tile.chebyshev_dist(home.entrance) <= radius);
    })) return true;
    int32_t rival = 0;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const auto& row = v.rows()[t];
        if (t != v.seat() && t != v.ally() && row.present && !row.dropped) rival = std::max(rival, row.score);
    }
    const int64_t gap = int64_t{v.score()} - int64_t{rival};
    const int64_t margin = params.cheerio_tight_margin;
    const uint64_t left = static_cast<uint64_t>(v.ticks_left());
    return gap <= margin && gap >= -margin && 2 * left < v.tick() + left;
}

}  // namespace ants::ai
