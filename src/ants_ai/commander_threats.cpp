// Issue #701: one shared enemy snapshot per look.
//
// Every CommanderBot module used to walk v.others() with its own copy of the same filter (`e.team != v.ally() &&
// e.hp`, then hats, mounds, ants walking into their hill...). run() now takes the enemy ants once, in v.others()
// order, and the modules ask the snapshot with an explicit ThreatFilter. The order is the view's own, so every
// "first match" and every tie stays exactly what the old loops chose.
#include "commander_state.hpp"

#include "ants_ai/hazard_safety.hpp"

namespace ants::ai {

void CommanderBot::State::look_threats(const BotView& v) const {
    threats.enemies.clear();
    // BotView never lists a dead ant, so `e.hp` holds for every listed one; it is kept so the filter reads as before.
    for (const auto& e : v.others())
        if (e.team != v.ally() && e.hp) threats.enemies.push_back(&e);
    threats.view = &v;
    threats.data = v.others().data();
    threats.count = v.others().size();
    threats.tick = v.tick();
}

const std::vector<const AntView*>& CommanderBot::State::enemies(const BotView& v) const {
    // run() takes the snapshot first thing; a call from outside a look (or with another view) refreshes it.
    if (threats.view != &v || threats.tick != v.tick() || threats.data != v.others().data() || threats.count != v.others().size())
        look_threats(v);
    return threats.enemies;
}

bool CommanderBot::State::threat_ok(const BotView& v, const AntView& e, uint8_t filter) const {
    if ((filter & kFighters) && e.type != Type::Combat) return false;
    if ((filter & kSkipEntering) && e.state == sim::UnitState::EnteringBase) return false;
    if ((filter & kSkipMound) && on_mound(v.grid(), e.tile)) return false;
    if ((filter & kSkipHats) && v.powerup_at(e.tile)) return false;
    if ((filter & (kSkipHats | kSkipMound | kSkipEntering)) != 0 && ant_submerged(v, e)) return false;
    return true;
}

bool CommanderBot::State::enemy_near(const BotView& v, Tile t, int32_t radius, uint8_t filter) const {
    for (const AntView* e : enemies(v))
        if (e->tile.chebyshev_dist(t) <= radius && threat_ok(v, *e, filter)) return true;
    return false;
}

}  // namespace ants::ai
