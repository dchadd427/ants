// The Auto camera's model (auto_camera.hpp, docs/REPLAYS.md "The camera"): which events of a match are action, which place has the most of it, whether the camera stays or moves, and how the view
// gets there.
#include "ants_app/auto_camera.hpp"

#include <algorithm>
#include <cmath>

namespace ants::app {

namespace {


/// What a cue of the engine means for the camera: how much it weighs, whether it is big (the only kind that counts at 4x and 8x), whether it is fighting, whether it belongs to the ant that
/// the cue names (the owner), and `at_hill` that it has no place of its own (the engine gives such cues to the player they are about, `target_player`) and means that player's hill.
struct CueWeight {
    float weight;
    bool big;
    bool fight;
    bool ant;
    bool at_hill;
    uint8_t kind;
    bool payoff;
    bool hill_threat;
};

constexpr uint8_t kKindEconomy = 0u;
constexpr uint8_t kKindCombat = 1u;
constexpr uint8_t kKindRaid = 2u;
constexpr uint8_t kKindFire = 3u;
constexpr uint8_t kKindBomb = 4u;
constexpr uint8_t kKindObjective = 5u;

constexpr uint8_t kind_bit(uint8_t k) noexcept { return static_cast<uint8_t>(1u << k); }

bool cue_weight(uint32_t sound, CueWeight& out) {
    namespace S = sim::SoundID;
    switch (sound) {
        case S::MeleeAttack:
        case S::AttackAlt:
        case S::HeavyPunch:
        case S::WaterAttack:
        case S::ThiefWhip:
            out = {AutoCamera::kBlow, false, true, true, false, kKindCombat, false, false};          // an ant strikes (the blow of its clip, broadcast, at the ant that struck)
            return true;
        case S::CombatNetFairy:
            out = {AutoCamera::kBrawl, false, true, false, false, kKindCombat, false, true};         // the dust ball of several ants fighting on one tile
            return true;
        case S::ThiefDive:
            out = {AutoCamera::kTheft, true, false, false, false, kKindRaid, true, true};            // a Thief dives into a hill
            return true;
        case S::ThiefEmerge:
            out = {AutoCamera::kTheftOut, false, false, false, false, kKindRaid, false, true};       // ... and comes out with the points
            return true;
        case S::BaseScoreDn:
            out = {AutoCamera::kScoreDown, true, false, false, false, kKindRaid, true, true};        // a hill's score drops (at that hill)
            return true;
        case S::BaseScoreUp:
            out = {AutoCamera::kBank, false, false, false, false, kKindEconomy, false, false};       // food is banked (a hill's score goes up, at that hill)
            return true;
        case S::Anthill:
        case S::BaseAlarmSiren:
            out = {AutoCamera::kRaid, false, false, false, true, kKindRaid, false, false};           // a Thief is at the hill of the raided player, or a base is under attack
            return true;
        case S::FireBeam:
        case S::FireErupt:
            out = {AutoCamera::kFire, true, false, false, false, kKindFire, false, true};            // a Fire ant lights a fire
            return true;
        case S::FireBurnout:
            out = {AutoCamera::kFireOut, false, false, false, false, kKindFire, false, false};
            return true;
        case S::BombDetonate:
            out = {AutoCamera::kBomb, true, false, false, false, kKindBomb, true, true};             // a bomb went off
            return true;
        case S::BombDefuseGrab:
            out = {AutoCamera::kDefuse, true, false, false, false, kKindBomb, false, true};          // a bomb is picked up to be defused
            return true;
        case S::BombPick:
            out = {AutoCamera::kBombMoved, false, false, false, false, kKindBomb, false, false};
            return true;
        case S::AntDrown:
            out = {AutoCamera::kDrown, false, false, false, false, kKindEconomy, false, false};      // an ant falls in the water
            return true;
        case S::PowerUpDrop:
            out = {AutoCamera::kPowerUp, false, false, false, false, kKindObjective, false, false};
            return true;
        case S::ShovelGravel:
        case S::ShovelWater:
            out = {AutoCamera::kBridge, false, false, false, false, kKindEconomy, false, false};     // a bridge goes up
            return true;
        case S::FoodGrab:
        case S::FoodHarvest:
            out = {AutoCamera::kCarry, false, false, true, false, kKindEconomy, false, false};       // an ant picks food up: it carries it home
            return true;
        default:
            return false;
    }
}

double distance(double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by); }

}  // namespace

void AutoCamera::set_mode(CameraMode mode) {
    if (mode == CameraMode::Manual) {
        if (mode_ == CameraMode::Manual && follow_player_ < 0) return;
        mode_ = CameraMode::Manual;
        follow_player_ = -1;
        resume_ = false;
        locked_ = false;
        focus_reason_ = FocusReason::Idle;
        vel_ = Point{};
        return;
    }
    if (mode_ == CameraMode::Auto && follow_player_ < 0) return;
    mode_ = CameraMode::Auto;
    follow_player_ = -1;
    locked_ = false;
    focus_reason_ = FocusReason::Idle;
    quiet_since_ms_ = -1.0;
    resume_ = true;
}

FollowTarget AutoCamera::follow_target() const noexcept {
    if (mode_ == CameraMode::Manual) return FollowTarget::Free;
    if (follow_player_ >= 0 && follow_player_ < static_cast<int>(sim::MAX_PLAYERS)) {
        return static_cast<FollowTarget>(follow_player_);
    }
    return FollowTarget::Auto;
}

void AutoCamera::set_follow_target(FollowTarget target) {
    if (target == FollowTarget::Free) {
        set_mode(CameraMode::Manual);
        return;
    }
    if (target == FollowTarget::Auto) {
        set_mode(CameraMode::Auto);
        return;
    }
    const int seat = static_cast<int>(target);
    if (seat < 0 || seat >= static_cast<int>(sim::MAX_PLAYERS)) {
        set_mode(CameraMode::Auto);
        return;
    }
    if (mode_ == CameraMode::Auto && follow_player_ == seat) return;
    mode_ = CameraMode::Auto;
    follow_player_ = seat;
    locked_ = false;
    focus_reason_ = FocusReason::PlayerLock;
    quiet_since_ms_ = -1.0;
    vel_ = Point{};
    resume_ = true;
}

void AutoCamera::set_follow_player(int value) {
    if (value <= static_cast<int>(FollowTarget::Free)) {
        set_follow_target(FollowTarget::Free);
    } else if (value == static_cast<int>(FollowTarget::Auto)) {
        set_follow_target(FollowTarget::Auto);
    } else if (value >= 0 && value < static_cast<int>(sim::MAX_PLAYERS)) {
        set_follow_target(static_cast<FollowTarget>(value));
    }
}

bool AutoCamera::take() {
    if (mode_ == CameraMode::Manual) return false;
    set_mode(CameraMode::Manual);                                                      // (a move in progress stops where the viewer's hand put the view)
    return true;
}

void AutoCamera::reset() {
    events_.clear();
    player_orders_.clear();
    last_order_ms_.fill(-1.0);
    sources_.clear();
    seen_.clear();
    alliances_.fill(255u);
    alliance_masks_.fill(0u);
    has_score_baseline_ = false;
    prev_scores_.fill(0);
    prev_leader_ = 255u;
    lead_swing_until_ms_ = -1.0;
    lead_swing_mask_ = 0u;
    match_time_remaining_ms_ = 0u;
    fog_ = false;
    fog_tactical_ = false;
    fog_revealed_.clear();
    has_last_ = false;
    deaths_ = 0;
    has_best_ = false;
    locked_ = false;
    focus_reason_ = FocusReason::Idle;
    quiet_since_ms_ = -1.0;
    locks_ = 0;
    has_target_ = false;
    vel_ = Point{};
    resume_ = has_follow_player();
    look_ms_ = 0.0;
}

void AutoCamera::set_hills(const std::vector<Point>& centres) { hills_ = centres; }

bool AutoCamera::visible(double x, double y) const noexcept {
    if (!fog_) return true;
    if (x < 0.0 || y < 0.0) return false;
    const uint64_t tx = static_cast<uint64_t>(x / 32.0);
    const uint64_t ty = static_cast<uint64_t>(y / 32.0);
    if (tx >= fog_w_ || ty >= fog_h_) return false;
    const uint64_t at = ty * fog_w_ + tx;
    const uint8_t min_vis = fog_tactical_ ? uint8_t{2} : uint8_t{1};
    return at < fog_revealed_.size() && fog_revealed_[static_cast<size_t>(at)] >= min_vis;
}

void AutoCamera::add(const Event& e, bool big) {
    if (follow_player_ < 0 && speed_ >= kBigOnlySpeed && !big) return;
    if (!visible(e.x, e.y)) return;
    events_.push_back(e);
    last_action_ = Point{e.x, e.y};
    has_last_ = true;
    if (events_.size() > kMostEvents) events_.erase(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(events_.size() - kMostEvents));
}

void AutoCamera::add_at(uint32_t ant, double x, double y, float weight, bool fight, bool big,
                        uint8_t team_hint, uint8_t secondary_hint,
                        EventKind kind, bool payoff, bool hill_threat) {
    Event e;
    e.ant = ant;
    e.x = x;
    e.y = y;
    e.weight = weight;
    e.fight = fight;
    e.payoff = payoff;
    e.hill_threat = hill_threat;
    e.kind = kind;
    e.team = team_hint;
    e.secondary_team = secondary_hint;
    e.at_ms = now_ms_;
    if (ant != 0) {
        const auto it = seen_.find(ant);
        if (it != seen_.end()) e.team = it->second.team;
    }
    add(e, big);
}

void AutoCamera::add_player_order(const Event& e) {
    if (!visible(e.x, e.y)) return;
    player_orders_.push_back(e);
    if (player_orders_.size() > kMostPlayerOrders) {
        player_orders_.erase(player_orders_.begin(),
                             player_orders_.begin() + static_cast<std::ptrdiff_t>(player_orders_.size() - kMostPlayerOrders));
    }
}

void AutoCamera::observe_cue(const sim::AudioEvent& cue) {
    if (cue.stop) return;
    CueWeight w{};
    if (!cue_weight(cue.sound_id, w)) return;
    if (w.at_hill) {
        if (cue.target_player >= hills_.size()) return;
        add_at(0, hills_[cue.target_player].x, hills_[cue.target_player].y, w.weight, w.fight, w.big,
               cue.target_player, 255, static_cast<EventKind>(w.kind), w.payoff, w.hill_threat);
        return;
    }
    const uint32_t ant = w.ant ? cue.owner : 0u;                                       // (0: nobody)
    uint8_t team_hint = 255;
    uint8_t secondary_hint = 255;
    if (cue.owner != 0) {
        const auto it = seen_.find(cue.owner);
        if (it != seen_.end()) team_hint = it->second.team;
    }
    if (team_hint == 255 && cue.target_player < sim::MAX_PLAYERS) {
        team_hint = cue.target_player;
    }
    // Attribute hill-centric cues (thefts & hill score changes) to both the hill's owner and any nearby acting ant.
    namespace S = sim::SoundID;
    const double wx = static_cast<double>(cue.world_x);
    const double wy = static_cast<double>(cue.world_y);
    if (cue.sound_id == S::ThiefDive || cue.sound_id == S::ThiefEmerge ||
        cue.sound_id == S::BaseScoreDn || cue.sound_id == S::BaseScoreUp) {
        double best_d = 160.0;
        uint8_t hill_team = 255;
        for (size_t h = 0; h < hills_.size() && h < sim::MAX_PLAYERS; ++h) {
            if (hills_[h].x == 0.0 && hills_[h].y == 0.0) continue;
            const double d = distance(wx, wy, hills_[h].x, hills_[h].y);
            if (d <= best_d) {
                best_d = d;
                hill_team = static_cast<uint8_t>(h);
            }
        }
        if (hill_team < sim::MAX_PLAYERS) {
            if (team_hint == 255) team_hint = hill_team;
            else if (team_hint != hill_team) secondary_hint = hill_team;
        }
        if (cue.sound_id == S::ThiefDive || cue.sound_id == S::ThiefEmerge) {
            uint32_t best_id = UINT32_MAX;
            uint8_t actor_team = 255;
            for (const auto& [id, s] : seen_) {
                if (s.dead || s.team >= sim::MAX_PLAYERS || s.team == hill_team) continue;
                if (distance(wx, wy, static_cast<double>(s.x), static_cast<double>(s.y)) <= 128.0 && id < best_id) {
                    best_id = id;
                    actor_team = s.team;
                }
            }
            if (actor_team < sim::MAX_PLAYERS) {
                if (team_hint == 255) team_hint = actor_team;
                else if (team_hint != actor_team) secondary_hint = actor_team;
            }
        }
    }
    add_at(ant, wx, wy, w.weight, w.fight, w.big, team_hint, secondary_hint,
           static_cast<EventKind>(w.kind), w.payoff, w.hill_threat);
}

void AutoCamera::observe_command(const sim::Command& cmd) {
    if (cmd.issuer >= sim::MAX_PLAYERS) return;
    double tx = 0.0;
    double ty = 0.0;
    float weight = 0.0f;
    bool fight = false;
    bool has_place = false;
    switch (cmd.type) {
        case sim::CommandType::GroupAttack:
            tx = static_cast<double>(cmd.tile_x) * 32.0 + 16.0;
            ty = static_cast<double>(cmd.tile_y) * 32.0 + 16.0;
            weight = kOrderAttack;
            fight = true;
            has_place = true;
            break;
        case sim::CommandType::GroupSpecial:
            tx = static_cast<double>(cmd.tile_x) * 32.0 + 16.0;
            ty = static_cast<double>(cmd.tile_y) * 32.0 + 16.0;
            weight = kOrderSpecial;
            has_place = true;
            break;
        case sim::CommandType::GroupMove:
            tx = static_cast<double>(cmd.tile_x) * 32.0 + 16.0;
            ty = static_cast<double>(cmd.tile_y) * 32.0 + 16.0;
            weight = kOrderMove;
            has_place = true;
            break;
        case sim::CommandType::Hatch:
            if (cmd.issuer < hills_.size() && (hills_[cmd.issuer].x != 0.0 || hills_[cmd.issuer].y != 0.0)) {
                tx = hills_[cmd.issuer].x;
                ty = hills_[cmd.issuer].y;
                weight = kOrderHatch;
                has_place = true;
            }
            break;
        case sim::CommandType::Stop: {
            double sx = 0.0;
            double sy = 0.0;
            int count = 0;
            for (const uint32_t id : cmd.ants) {
                const auto it = seen_.find(id);
                if (it != seen_.end() && it->second.team == cmd.issuer && !it->second.dead) {
                    sx += static_cast<double>(it->second.x);
                    sy += static_cast<double>(it->second.y);
                    ++count;
                }
            }
            if (count > 0) {
                tx = sx / static_cast<double>(count);
                ty = sy / static_cast<double>(count);
                weight = kOrderStop;
                has_place = true;
            }
            break;
        }
        default:
            return;
    }
    if (!has_place) return;
    Event place;
    place.ant = 0;
    place.x = tx;
    place.y = ty;
    place.weight = weight;
    place.fight = fight;
    place.team = cmd.issuer;
    place.at_ms = now_ms_;
    add_player_order(place);
    last_order_ms_[cmd.issuer] = now_ms_;

    // Attach lightweight tracking markers to up to 6 ordered ants so the camera follows moving squads smoothly.
    if (sim::is_group_order(cmd.type)) {
        size_t attached = 0;
        for (const uint32_t id : cmd.ants) {
            if (attached >= 6u) break;
            const auto it = seen_.find(id);
            if (it == seen_.end() || it->second.team != cmd.issuer || it->second.dead) continue;
            Event trail;
            trail.ant = id;
            trail.x = static_cast<double>(it->second.x);
            trail.y = static_cast<double>(it->second.y);
            trail.weight = kOrderAnt;
            trail.fight = fight;
            trail.team = cmd.issuer;
            trail.at_ms = now_ms_;
            add_player_order(trail);
            ++attached;
        }
    }
}

bool AutoCamera::are_allies(uint8_t a, uint8_t b) const noexcept {
    if (a >= sim::MAX_PLAYERS || b >= sim::MAX_PLAYERS) return false;
    if (a == b) return true;
    if (alliance_masks_[a] != 0u || alliance_masks_[b] != 0u) {
        return ((alliance_masks_[a] >> b) & 1u) != 0u && ((alliance_masks_[b] >> a) & 1u) != 0u;
    }
    return alliances_[a] == b && alliances_[b] == a;
}

bool AutoCamera::has_hostile_pair(uint32_t team_mask) const noexcept {
    if ((team_mask & (team_mask - 1u)) == 0u) return false;
    for (uint8_t a = 0u; a < sim::MAX_PLAYERS; ++a) {
        if (((team_mask >> a) & 1u) == 0u) continue;
        for (uint8_t b = static_cast<uint8_t>(a + 1u); b < sim::MAX_PLAYERS; ++b) {
            if (((team_mask >> b) & 1u) == 0u) continue;
            if (!are_allies(a, b)) return true;
        }
    }
    return false;
}

bool AutoCamera::near_hill(double x, double y, double radius) const noexcept {
    for (const Point& h : hills_) {
        if (h.x == 0.0 && h.y == 0.0) continue;
        if (distance(x, y, h.x, h.y) <= radius) return true;
    }
    return false;
}

uint32_t AutoCamera::alive_teams_near(double x, double y, double radius, int* out_carriers) const noexcept {
    uint32_t mask = 0u;
    int carriers = 0;
    for (const auto& [id, s] : seen_) {
        (void)id;
        if (s.dead || s.drowning || s.team >= sim::MAX_PLAYERS) continue;
        const double sx = static_cast<double>(s.x);
        const double sy = static_cast<double>(s.y);
        if (!visible(sx, sy)) continue;
        if (distance(x, y, sx, sy) <= radius) {
            mask |= (1u << s.team);
            if (s.carrying || s.carried_points > 0) ++carriers;
        }
    }
    if (out_carriers != nullptr) *out_carriers = carriers;
    return mask;
}

void AutoCamera::observe_scores(const sim::WorldState& world) {
    int32_t top_score = 0;
    uint8_t leader = 255u;
    uint32_t top_mask = 0u;
    for (uint8_t p = 0u; p < sim::MAX_PLAYERS; ++p) {
        const int32_t sc = world.player_scores[p];
        if (sc > top_score) {
            top_score = sc;
            leader = p;
            top_mask = (1u << p);
        } else if (sc > 0 && sc == top_score) {
            top_mask |= (1u << p);
        }
    }
    if (!has_score_baseline_) {
        prev_scores_ = world.player_scores;
        prev_leader_ = leader;
        has_score_baseline_ = true;
        return;
    }
    if (world.player_scores == prev_scores_) return;

    if (top_score > 0) {
        uint32_t swing_mask = 0u;
        const bool lead_changed = (leader < sim::MAX_PLAYERS && prev_leader_ < sim::MAX_PLAYERS &&
                                   !are_allies(leader, prev_leader_)) ||
                                  (prev_leader_ < sim::MAX_PLAYERS &&
                                   ((top_mask & ~(1u << prev_leader_)) != 0u) &&
                                   has_hostile_pair(top_mask | (1u << prev_leader_)));
        if (lead_changed) {
            swing_mask |= top_mask;
            if (prev_leader_ < sim::MAX_PLAYERS) swing_mask |= (1u << prev_leader_);
        }
        // Also detect major comeback swings (>= 50 pt gain/steal narrowing a close race within 25% of leader).
        for (uint8_t p = 0u; p < sim::MAX_PLAYERS; ++p) {
            const int32_t delta = world.player_scores[p] - prev_scores_[p];
            if (delta >= 50 && world.player_scores[p] > 0 &&
                world.player_scores[p] * 4 >= top_score * 3) {
                swing_mask |= (1u << p);
            } else if (delta <= -50 && prev_leader_ < sim::MAX_PLAYERS && are_allies(p, prev_leader_)) {
                swing_mask |= (1u << p);
            }
        }
        if (swing_mask != 0u) {
            lead_swing_mask_ = swing_mask;
            lead_swing_until_ms_ = now_ms_ + kLeadSwingMs;
        }
    }
    prev_scores_ = world.player_scores;
    if (leader < sim::MAX_PLAYERS) prev_leader_ = leader;
}

void AutoCamera::observe_world(const sim::WorldState& world) {
    alliances_ = world.player_alliances;
    alliance_masks_ = world.player_alliance_masks;
    match_time_remaining_ms_ = world.match_time_remaining_ms;
    observe_scores(world);
    fog_ = world.fog_of_war_enabled;                                                   // (with a Fog of War only actively visible tiles are seen)
    fog_tactical_ = world.fog_of_war_enabled && world.fog_tactical && !world.fog_visibility.empty();
    if (fog_) {
        fog_w_ = world.width;
        fog_h_ = world.height;
        fog_revealed_ = fog_tactical_ ? world.fog_visibility : world.fog_revealed;
    } else {
        fog_revealed_.clear();
    }
    next_.clear();
    next_.reserve(world.ants.size());
    for (const sim::AntSnapshot& ant : world.ants) {                                   // (in the world's order: what is found first is the same in every run)
        Seen now;
        now.hp = ant.hp;
        now.x = ant.px;
        now.y = ant.py;
        now.team = ant.player_id;
        now.raw_type = ant.raw_type;
        now.carried_points = ant.carried_points;
        now.dead = ant.hp == 0 || ant.state == sim::UnitState::Dead;
        now.drowning = ant.is_drowning || ant.state == sim::UnitState::Drowning;
        now.carrying = ant.is_holding;
        now.busy = (ant.action != 0);
        const auto before = seen_.find(ant.id);
        if (before != seen_.end() && !now.dead && !now.drowning) {
            now.moving = (now.x != before->second.x || now.y != before->second.y);
        }
        next_[ant.id] = now;
        if (before == seen_.end() || before->second.dead || before->second.drowning || now.drowning) continue;
        if (now.hp < before->second.hp) {
            add_at(ant.id, ant.px, ant.py, kHit, true, false, ant.player_id, 255, EventKind::Combat, false, false);
        }
        if (now.dead) {                                                                // (it lies there for a moment, then it is gone)
            add_at(ant.id, ant.px, ant.py, kDeath, true, true, ant.player_id, 255, EventKind::Combat, true, true);
            ++deaths_;
        } else if (before->second.raw_type == sim::AntType::Worker && now.raw_type != sim::AntType::Worker) {
            add_at(ant.id, ant.px, ant.py, kPowerUpPickup, false, false, ant.player_id, 255, EventKind::Objective, false, false);
        }
    }
    seen_.swap(next_);
}

double AutoCamera::influence(const Event& e) const noexcept {
    const double age = now_ms_ - e.at_ms;
    if (age >= kWindowMs) return 0.0;
    return static_cast<double>(e.weight) * (1.0 - age / kWindowMs);
}

bool AutoCamera::near_player_presence(double x, double y, uint8_t player) const noexcept {
    if (player < hills_.size() && (hills_[player].x != 0.0 || hills_[player].y != 0.0)) {
        if (distance(x, y, hills_[player].x, hills_[player].y) <= kRadius) return true;
    }
    for (const auto& [id, s] : seen_) {
        (void)id;
        if (s.team != player) continue;
        if (distance(x, y, static_cast<double>(s.x), static_cast<double>(s.y)) <= kRadius) return true;
    }
    return false;
}

bool AutoCamera::event_belongs_to_player(const Event& e, uint8_t player) const noexcept {
    uint8_t team = e.team;
    if (e.ant != 0) {
        const auto it = seen_.find(e.ant);
        if (it != seen_.end()) team = it->second.team;
    }
    if (team == player || e.secondary_team == player) return true;
    if (team < sim::MAX_PLAYERS) {
        // Enemy fight/kill directly beside player's own ants or hill is an active skirmish involving this player.
        return e.fight && near_player_presence(e.x, e.y, player);
    }
    return near_player_presence(e.x, e.y, player);                                     // neutral world cue (explosion/brawl/fire) right next to player's ants or hill
}

bool AutoCamera::player_fallback_point(uint8_t player, Point& out) const noexcept {
    struct Cand {
        uint32_t id;
        double x;
        double y;
        bool active;
    };
    std::vector<Cand> cands;
    for (const auto& [id, s] : seen_) {
        if (s.team != player || s.dead || s.drowning) continue;
        const double sx = static_cast<double>(s.x);
        const double sy = static_cast<double>(s.y);
        if (!visible(sx, sy)) continue;
        cands.push_back(Cand{id, sx, sy, s.moving || s.carrying || s.busy});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.id < b.id; });
    auto pick_cluster = [&](bool active_only) -> bool {
        double best_score = 0.0;
        Point best_pt{};
        bool found = false;
        for (const Cand& c : cands) {
            if (active_only && !c.active) continue;
            double score = 0.0;
            double sx = 0.0;
            double sy = 0.0;
            for (const Cand& other : cands) {
                if (active_only && !other.active) continue;
                if (distance(c.x, c.y, other.x, other.y) <= kRadius) {
                    const double w = other.active ? 2.0 : 1.0;
                    score += w;
                    sx += other.x * w;
                    sy += other.y * w;
                }
            }
            if (score > best_score) {
                best_score = score;
                best_pt = Point{sx / score, sy / score};
                found = true;
            }
        }
        if (found) out = best_pt;
        return found;
    };
    if (pick_cluster(true)) return true;
    if (pick_cluster(false)) return true;
    if (player < hills_.size() && (hills_[player].x != 0.0 || hills_[player].y != 0.0) &&
        visible(hills_[player].x, hills_[player].y)) {
        out = hills_[player];
        return true;
    }
    return false;
}

void AutoCamera::gather() {
    sources_.clear();
    std::unordered_map<uint32_t, size_t> of_ant;                                       // (only looked up, never walked: the order of the sources is the order of the events)
    const bool filter_player = has_follow_player();
    const uint8_t player = filter_player ? static_cast<uint8_t>(follow_player_) : uint8_t{255};
    auto ingest = [&](const std::vector<Event>& list) {
        for (const Event& e : list) {
            const double inf = influence(e);
            if (inf <= 0.0) continue;
            if (filter_player && !event_belongs_to_player(e, player)) continue;
            const uint8_t kbit = kind_bit(static_cast<uint8_t>(e.kind));
            if (e.ant == 0) {
                Source place;
                place.x = e.x;
                place.y = e.y;
                place.score = inf;
                place.fight = e.fight ? inf : 0.0;
                place.latest_payoff_ms = e.payoff ? e.at_ms : -1e9;
                place.team = e.team;
                place.secondary_team = e.secondary_team;
                place.kind_mask = kbit;
                place.hill_threat = e.hill_threat;
                place.ant = false;
                sources_.push_back(place);
                continue;
            }
            const auto found = of_ant.find(e.ant);
            size_t at = 0;
            if (found == of_ant.end()) {
                at = sources_.size();
                of_ant[e.ant] = at;
                Source unit;
                unit.x = e.x;
                unit.y = e.y;
                unit.team = e.team;
                unit.secondary_team = e.secondary_team;
                unit.ant = true;
                sources_.push_back(unit);
            } else {
                at = found->second;
            }
            Source& s = sources_[at];
            s.score += inf;
            if (e.fight) s.fight += inf;
            if (e.payoff && e.at_ms > s.latest_payoff_ms) s.latest_payoff_ms = e.at_ms;
            s.kind_mask |= kbit;
            s.hill_threat = s.hill_threat || e.hill_threat;
            if (e.secondary_team < sim::MAX_PLAYERS && s.secondary_team == 255u) {
                s.secondary_team = e.secondary_team;
            }
            s.x = e.x;                                                                 // (the place of the ant's latest event ... )
            s.y = e.y;
            const auto here = seen_.find(e.ant);
            if (here != seen_.end()) {                                                 // ... unless the ant is in the world: then where it is now (the camera follows the ants), and its side
                s.x = static_cast<double>(here->second.x);
                s.y = static_cast<double>(here->second.y);
                s.team = here->second.team;
            }
        }
    };
    ingest(events_);
    if (filter_player) ingest(player_orders_);
    sources_.erase(std::remove_if(sources_.begin(), sources_.end(), [this](const Source& s) { return !visible(s.x, s.y); }), sources_.end());
}

AutoCamera::Disc AutoCamera::disc(double x, double y) const noexcept {
    Disc d;
    double sx = 0.0;
    double sy = 0.0;
    double focus_wsum = 0.0;
    double focus_sx = 0.0;
    double focus_sy = 0.0;
    int fighters = 0;
    uint32_t fight_sides = 0u;
    uint32_t all_sides = 0u;
    uint8_t kinds = 0u;
    bool has_hill_threat = false;
    bool has_high_impact = false;
    double latest_payoff = -1e9;
    constexpr uint8_t kHighImpactMask = kind_bit(kKindCombat) | kind_bit(kKindRaid) |
                                        kind_bit(kKindFire) | kind_bit(kKindBomb) | kind_bit(kKindObjective);

    for (const Source& s : sources_) {
        if (distance(s.x, s.y, x, y) > kRadius) continue;
        d.score += s.score;
        sx += s.x * s.score;
        sy += s.y * s.score;
        d.any = true;
        kinds |= s.kind_mask;
        has_hill_threat = has_hill_threat || s.hill_threat;
        if (s.latest_payoff_ms > latest_payoff) latest_payoff = s.latest_payoff_ms;
        const bool source_high = (s.kind_mask & kHighImpactMask) != 0u;
        if (source_high) has_high_impact = true;
        const double fw = source_high ? s.score : s.score * kPassiveEconomyScale;
        focus_wsum += fw;
        focus_sx += s.x * fw;
        focus_sy += s.y * fw;
        if (s.team < sim::MAX_PLAYERS && source_high) all_sides |= (1u << s.team);
        if (s.secondary_team < sim::MAX_PLAYERS && source_high) all_sides |= (1u << s.secondary_team);
        if (s.ant && s.fight >= kFighter) {
            ++fighters;
            if (s.team < 32u) fight_sides |= (1u << s.team);
        }
    }
    if (!d.any || d.score <= 0.0) {
        d.any = false;
        return d;
    }
    if (has_high_impact && focus_wsum > 0.0) {
        d.cx = focus_sx / focus_wsum;
        d.cy = focus_sy / focus_wsum;
    } else {
        d.cx = sx / d.score;
        d.cy = sy / d.score;
    }
    d.recent_payoff = (latest_payoff >= 0.0) && (now_ms_ - latest_payoff <= kPayoffHoldMs);

    const bool multi_side_fight = has_hostile_pair(fight_sides);
    if (multi_side_fight) {
        d.score *= 1.0 + kCrowd * static_cast<double>(std::min(fighters - 1, kCrowdCap));      // a fight of two sides or more
    }

    if (has_follow_player()) {
        d.reason = FocusReason::PlayerLock;
        return d;
    }

    const bool has_combat = (kinds & kind_bit(kKindCombat)) != 0u;
    const bool has_raid = (kinds & kind_bit(kKindRaid)) != 0u;
    const bool has_fire = (kinds & kind_bit(kKindFire)) != 0u;
    const bool has_bomb = (kinds & kind_bit(kKindBomb)) != 0u;
    const bool has_objective = (kinds & kind_bit(kKindObjective)) != 0u;
    const bool has_economy = (kinds & kind_bit(kKindEconomy)) != 0u;

    int carriers = 0;
    const uint32_t alive_near = alive_teams_near(d.cx, d.cy, kContestRadiusPx, &carriers);
    const bool hostile_present = has_hostile_pair(all_sides) || has_hostile_pair(alive_near);

    bool contested_objective = false;
    if (has_objective && has_hostile_pair(alive_near)) {
        d.score += kContestedObjectiveBonus;
        contested_objective = true;
    }

    bool hill_crisis = false;
    if (!hills_.empty() && has_hill_threat && near_hill(d.cx, d.cy, kHillZonePx)) {
        if (has_raid || multi_side_fight || ((has_fire || has_bomb) && (hostile_present || has_combat))) {
            d.score *= (1.0 + kHillCrisisBonus);
            hill_crisis = true;
        }
    }

    int high_categories = 0;
    if (multi_side_fight) ++high_categories;
    if (has_bomb && has_hill_threat) ++high_categories;
    if (has_fire && has_hill_threat) ++high_categories;
    if (has_raid && has_hill_threat) ++high_categories;
    if (high_categories >= 2 && (hostile_present || (has_raid && has_hill_threat))) {
        d.score *= 1.0 + kComboBonus * static_cast<double>(std::min(high_categories - 1, 2));
    }

    bool food_clash = false;
    if (multi_side_fight && (has_economy || carriers >= 2)) {
        d.score *= (1.0 + kFoodClashBonus);
        food_clash = true;
    }

    bool lead_swing = false;
    if (lead_swing_until_ms_ >= 0.0 && now_ms_ <= lead_swing_until_ms_ &&
        (((all_sides | alive_near) & lead_swing_mask_) != 0u) &&
        (has_combat || has_raid || has_bomb || has_fire || has_economy)) {
        d.score *= (1.0 + kLeadSwingBonus);
        lead_swing = true;
    }

    bool late_push = false;
    if (match_time_remaining_ms_ > 0u && match_time_remaining_ms_ <= kLateMatchWindowMs &&
        (has_combat || has_raid || has_bomb || has_fire)) {
        d.score *= (1.0 + kLateMatchBonus);
        late_push = true;
    }

    if (hill_crisis && has_raid) d.reason = FocusReason::HillRaid;
    else if (hill_crisis && has_fire) d.reason = FocusReason::FireTrap;
    else if (has_bomb && has_hill_threat) d.reason = FocusReason::BombBlast;
    else if (contested_objective) d.reason = FocusReason::ObjectiveContest;
    else if (food_clash) d.reason = FocusReason::FoodClash;
    else if (lead_swing) d.reason = FocusReason::LeadSwing;
    else if (late_push) d.reason = FocusReason::LatePush;
    else if (has_fire && has_hill_threat) d.reason = FocusReason::FireTrap;
    else if (has_raid) d.reason = FocusReason::HillRaid;
    else d.reason = FocusReason::Skirmish;
    return d;
}

bool AutoCamera::best_disc(Disc& out, Point& at) const {
    bool found = false;
    for (const Source& s : sources_) {
        const Disc d = disc(s.x, s.y);
        if (!d.any || (found && d.score <= out.score)) continue;
        out = d;
        found = true;
    }
    if (!found) return false;
    // Two-pass mean-shift refinement centers multi-ant skirmishes cleanly on their combat centroid.
    for (int pass = 0; pass < 2; ++pass) {
        const Disc moved = disc(out.cx, out.cy);
        if (moved.any && moved.score >= out.score) out = moved;
        else break;
    }
    at = Point{out.cx, out.cy};
    return true;
}

bool AutoCamera::hot_spot(Point& out) const {
    const double thresh = has_follow_player() ? kPlayerQuietScore : kQuietScore;
    if (!has_best_ || best_.score < thresh) return false;
    out = best_at_;
    return true;
}

bool AutoCamera::target(Point& out) const {
    if (!has_target_) return false;
    out = target_;
    return true;
}

bool AutoCamera::gliding() const noexcept {
    return has_target_ && (distance(pos_.x, pos_.y, target_.x, target_.y) > kGlidingPx || std::hypot(vel_.x, vel_.y) > kGlidingSpeed);
}

void AutoCamera::lock_on(const Point& at, const Point& cam, FocusReason reason) {
    anchor_ = at;
    target_ = at;
    has_target_ = true;
    locked_ = true;
    focus_reason_ = reason;
    lock_since_ms_ = now_ms_;
    quiet_since_ms_ = -1.0;
    ++locks_;
    pos_ = cam;                                                                        // (the spring begins where the view is, with the speed it has: no snap)
}

// Every kEvalMs: where the action is, and whether the camera stays or moves
void AutoCamera::look(const Point& cam) {
    gather();
    has_best_ = best_disc(best_, best_at_);
    if (mode_ != CameraMode::Auto) return;

    if (has_follow_player()) {
        const uint8_t player = static_cast<uint8_t>(follow_player_);
        if (resume_) {
            resume_ = false;
            Point fb;
            if (has_best_ && best_.score >= kPlayerEngageScore) {
                lock_on(best_at_, cam, FocusReason::PlayerLock);
            } else if (player_fallback_point(player, fb)) {
                target_ = fb;
                has_target_ = true;
                focus_reason_ = FocusReason::PlayerLock;
                pos_ = cam;
            }
            return;
        }
        if (!locked_) {
            Point fb;
            if (has_best_ && best_.score >= kPlayerEngageScore) {
                lock_on(best_at_, cam, FocusReason::PlayerLock);
            } else if (player_fallback_point(player, fb)) {
                if (!has_target_) {
                    target_ = fb;
                    has_target_ = true;
                    focus_reason_ = FocusReason::PlayerLock;
                    pos_ = cam;
                } else {
                    target_.x += (fb.x - target_.x) * kFollow;
                    target_.y += (fb.y - target_.y) * kFollow;
                }
            }
            return;
        }

        Disc here = disc(anchor_.x, anchor_.y);
        if (here.any) {
            anchor_.x += (here.cx - anchor_.x) * kFollow;
            anchor_.y += (here.cy - anchor_.y) * kFollow;
            here = disc(anchor_.x, anchor_.y);
        }
        if (here.score < kPlayerQuietScore) {
            if (quiet_since_ms_ < 0.0) quiet_since_ms_ = now_ms_;
        } else {
            quiet_since_ms_ = -1.0;
        }
        const double held = now_ms_ - lock_since_ms_;
        const bool elsewhere = has_best_ && distance(best_at_.x, best_at_.y, anchor_.x, anchor_.y) > kRadius;
        const bool fresh_order = last_order_ms_[player] > lock_since_ms_ && (now_ms_ - last_order_ms_[player]) <= 1200.0;
        if (elsewhere && held >= kPlayerMinSwitchMs && fresh_order && best_.score >= static_cast<double>(kOrderMove) * 0.65) {
            lock_on(best_at_, cam, FocusReason::PlayerLock);
            return;
        }
        if (held < kPlayerDwellMs) return;
        if (elsewhere && best_.score >= kClearlyBusier * std::max(here.score, kPlayerEngageScore)) {
            lock_on(best_at_, cam, FocusReason::PlayerLock);
        } else if (quiet_since_ms_ >= 0.0 && now_ms_ - quiet_since_ms_ >= kPlayerDieOutMs) {
            locked_ = false;
        }
        return;
    }

    if (resume_) {                                                                     // the button: to the busiest place now, else to where the last thing happened
        resume_ = false;
        if (has_best_ && best_.score >= kEngageScore) {
            lock_on(best_at_, cam, best_.reason);
        } else if (has_last_) {
            target_ = last_action_;
            has_target_ = true;
            pos_ = cam;
        }
        return;
    }
    if (!locked_) {
        if (has_best_ && best_.score >= kEngageScore) lock_on(best_at_, cam, best_.reason);
        return;
    }

    Disc here = disc(anchor_.x, anchor_.y);                                            // the action that is watched: follow its ants
    if (here.any) {
        anchor_.x += (here.cx - anchor_.x) * kFollow;
        anchor_.y += (here.cy - anchor_.y) * kFollow;
        here = disc(anchor_.x, anchor_.y);
    }
    if (here.any && here.score >= kQuietScore) {
        focus_reason_ = here.reason;
    }
    if (here.score < kQuietScore) {
        if (quiet_since_ms_ < 0.0) quiet_since_ms_ = now_ms_;
    } else {
        quiet_since_ms_ = -1.0;
    }
    if (now_ms_ - lock_since_ms_ < kDwellMs) return;                                   // the minimum stay
    if (here.recent_payoff && here.score >= kQuietScore) return;                       // stay through the payoff (kill, bomb blast, hill steal) before cutting away
    const bool elsewhere = has_best_ && distance(best_at_.x, best_at_.y, anchor_.x, anchor_.y) > kRadius;
    if (elsewhere && best_.score >= kClearlyBusier * std::max(here.score, kEngageScore)) {
        lock_on(best_at_, cam, best_.reason);                                          // another place is clearly busier (than the watched one, or than an engaging one when it has cooled: a place that has just engaged does not take the camera from a fight that is dying down)
    } else if (quiet_since_ms_ >= 0.0 && now_ms_ - quiet_since_ms_ >= kDieOutMs) {
        locked_ = false;                                                               // the action has died out: the view stays where it is, and the next action that engages takes it
        focus_reason_ = FocusReason::Idle;
    }
}

// The view's middle goes to the target with a critically damped spring (the same formula whatever the frame rate), at most kMaxSpeed
void AutoCamera::chase(double dt_s) {
    if (dt_s <= 0.0) return;
    const double smooth = kSmoothMs / 1000.0;
    const double omega = 2.0 / smooth;
    const double x = omega * dt_s;
    const double damp = 1.0 / (1.0 + x + 0.48 * x * x + 0.235 * x * x * x);
    double cx = pos_.x - target_.x;
    double cy = pos_.y - target_.y;
    const double reach = kMaxSpeed * smooth;
    const double gap = std::hypot(cx, cy);
    if (gap > reach) {
        cx *= reach / gap;
        cy *= reach / gap;
    }
    const double goal_x = pos_.x - cx;
    const double goal_y = pos_.y - cy;
    const double tx = (vel_.x + omega * cx) * dt_s;
    const double ty = (vel_.y + omega * cy) * dt_s;
    vel_.x = (vel_.x - omega * tx) * damp;
    vel_.y = (vel_.y - omega * ty) * damp;
    double nx = goal_x + (cx + tx) * damp;
    double ny = goal_y + (cy + ty) * damp;
    if ((target_.x - pos_.x) * (nx - target_.x) + (target_.y - pos_.y) * (ny - target_.y) > 0.0) {      // it would pass the target: it stops there
        nx = target_.x;
        ny = target_.y;
        vel_ = Point{};
    }
    pos_ = Point{nx, ny};
}

bool AutoCamera::step(double dt_ms, const Point& cam, bool zoomed, Point& out) {
    now_ms_ += dt_ms;
    events_.erase(std::remove_if(events_.begin(), events_.end(), [&](const Event& e) { return now_ms_ - e.at_ms >= kWindowMs; }), events_.end());
    player_orders_.erase(std::remove_if(player_orders_.begin(), player_orders_.end(), [&](const Event& e) { return now_ms_ - e.at_ms >= kWindowMs; }), player_orders_.end());
    look_ms_ += dt_ms;
    if (look_ms_ >= kEvalMs) {
        look_ms_ = 0.0;
        look(cam);
    } else if (resume_ && mode_ == CameraMode::Auto) {
        look(cam);                                                                     // (the button does not wait for the next look)
    }
    if (mode_ != CameraMode::Auto || !has_target_) return false;

    if (zoomed) pos_ = cam;                                                            // a zoom moved the middle of the view: the spring goes on from there, back to the place
    if (locked_) target_ = anchor_;
    chase(dt_ms / 1000.0);
    out = pos_;
    return zoomed || std::hypot(vel_.x, vel_.y) > kStillSpeed || distance(pos_.x, pos_.y, cam.x, cam.y) > kStillPx;      // (a view that is where the spring is, and still, is left alone)
}

}  // namespace ants::app
