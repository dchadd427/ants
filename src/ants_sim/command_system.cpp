// SimulationEngine::apply_command: the validated entry through which players change the simulation (include/ants_sim/command.hpp).
//
// Every machine of a lock-step match runs this with the same commands in the same order, so everything here must be deterministic and must
// not trust the command: the issuer is stamped by the transport, ants are looked up by id and kept only when they belong to the issuer, tiles
// are range checked, an answer to an invitation needs the invitation.
#include "ants_sim/sim_engine.hpp"
#include "sim_engine_impl.hpp"

#include "ants_sim/emote.hpp"

#include <algorithm>
#include <cstdlib>

namespace ants::sim {

namespace {
// Steam v1 per-class emote voice bark (`Vo<Class>Emote1..4`, #430/#432) and emote foley SFX (`EmoteWave..EmoteDance`).
uint32_t emote_voice_sound(EmoteKind kind, AntType type) noexcept {
    const uint8_t raw_kind = static_cast<uint8_t>(kind);
    const uint32_t slot = (raw_kind >= kEmoteKindFirst && raw_kind <= kEmoteKindLast)
        ? static_cast<uint32_t>(raw_kind - kEmoteKindFirst)
        : 0u;
    uint32_t base = SoundID::VoWorkerEmote1;
    switch (type) {
        case AntType::Combat:  base = SoundID::VoCombatEmote1; break;
        case AntType::Bomber:  base = SoundID::VoBomberEmote1; break;
        case AntType::Fire:    base = SoundID::VoFireEmote1; break;
        case AntType::Thief:   base = SoundID::VoThiefEmote1; break;
        case AntType::Swimmer: base = SoundID::VoSwimmerEmote1; break;
        case AntType::Worker:  base = SoundID::VoWorkerEmote1; break;
    }
    return base + slot;
}

uint32_t emote_sfx_sound(EmoteKind kind) noexcept {
    switch (kind) {
        case EmoteKind::Wave:  return SoundID::EmoteWave;
        case EmoteKind::Cheer: return SoundID::EmoteCheer;
        case EmoteKind::Taunt: return SoundID::EmoteTaunt;
        case EmoteKind::Dance: return SoundID::EmoteDance;
        case EmoteKind::None:  break;
    }
    return SoundID::EmoteWave;
}

bool ant_can_emote(const AntUnit& a) noexcept {
    if (a.removed || a.hp == 0 || a.frozen) return false;
    if (a.state == UnitState::Idle || a.state == UnitState::GuardIdle) return a.waypoints.empty();
    const bool no_target = a.orig_order_tile.x < 0 || (a.orig_order_tile.x == AntUnit::kClassicNoOrderTileX && a.orig_order_tile.y == AntUnit::kClassicNoOrderTileY);
    return a.state == UnitState::Swimming && a.waypoints.empty() && no_target;      // an idle swimmer afloat
}
}  // namespace

CommandResult SimulationEngine::apply_command(const Command& cmd) {
    using Status = CommandResult::Status;
    CommandResult res;
    if (cmd.issuer >= MAX_PLAYERS || (impl_->roster_mask_ & (1u << cmd.issuer)) == 0) {    // a team without a player has no voice
        res.status = Status::RejectedIssuer;
        return res;
    }
    if (cmd.type == CommandType::None || cmd.type > CommandType::Last) {
        res.status = Status::RejectedMalformed;
        return res;
    }
    if (impl_->match_state_ == MatchState::GameOver) {           // nothing changes after the end of the match
        res.status = Status::Ignored;
        return res;
    }
    if ((impl_->dropped_mask_ & (1u << cmd.issuer)) != 0) {      // a team that dropped out no longer acts (its ants are dying)
        res.status = Status::Ignored;
        return res;
    }

    // The issuer's own ants among the named ones, each once, in the order given (the group order sorts them with an exchange sort that is not
    // stable, so the order of the selection is part of the outcome)
    auto own_ants = [&](const Command& c) {
        std::vector<uint32_t> own;
        for (uint32_t id : c.ants) {
            const AntUnit* u = impl_->find_unit(id);
            if (u == nullptr || u->removed || u->player_id != c.issuer) continue;
            if (std::find(own.begin(), own.end(), id) != own.end()) continue;
            own.push_back(id);
        }
        return own;
    };
    auto valid_other = [&](const Command& c) { return c.other_player < MAX_PLAYERS && c.other_player != c.issuer; };

    switch (cmd.type) {
        case CommandType::GroupMove:
        case CommandType::GroupSpecial:
        case CommandType::GroupAttack: {
            if (cmd.ants.empty() || cmd.ants.size() > kMaxCommandAnts || !impl_->grid_.in_bounds(cmd.tile_x, cmd.tile_y)) {
                res.status = Status::RejectedMalformed;
                return res;
            }
            const std::vector<uint32_t> own = own_ants(cmd);
            res.ants_ordered = static_cast<uint32_t>(own.size());
            if (own.empty()) {
                res.status = Status::Ignored;
                return res;
            }
            for (uint32_t id : own) cancel_emote(id);                  // an order always wins over a flourish: no delay for the ant
            const TileCoord tile{cmd.tile_x, cmd.tile_y};
            if (cmd.type == CommandType::GroupMove) res.ack_ant = issue_group_move_order(own, tile, &res.needing_order);
            else if (cmd.type == CommandType::GroupSpecial) res.ack_ant = issue_group_special_order(own, tile, &res.needing_order);
            else res.ack_ant = issue_group_attack_order(own, tile, &res.needing_order);
            res.status = Status::Applied;
            return res;
        }
        case CommandType::Stop: {
            if (cmd.ants.empty() || cmd.ants.size() > kMaxCommandAnts) {
                res.status = Status::RejectedMalformed;
                return res;
            }
            const std::vector<uint32_t> own = own_ants(cmd);
            if (own.empty()) {
                res.status = Status::Ignored;
                return res;
            }
            for (uint32_t id : own) {
                cancel_emote(id);
                if (stop_ant(id)) ++res.ants_ordered;
            }
            res.status = Status::Applied;
            return res;
        }
        case CommandType::Emote: {
            const EmoteKind kind = emote_kind_from_byte(cmd.other_player);
            if (kind == EmoteKind::None || cmd.ants.empty() || cmd.ants.size() > kMaxCommandAnts) {
                res.status = Status::RejectedMalformed;
                return res;
            }
            const std::vector<uint32_t> own = own_ants(cmd);
            if (own.empty()) {
                res.status = Status::Ignored;
                return res;
            }
            uint32_t voice_ant = 0;
            for (uint32_t id : own) {
                if (start_emote(id, kind)) {
                    if (res.ants_ordered++ == 0) voice_ant = id;       // one cue per command, never a choir for a big selection
                }
            }
            if (voice_ant != 0) {
                const AntUnit* v = impl_->find_unit(voice_ant);
                const AntType vtype = impl_->type_of(*v);
                impl_->audio_queue_.push_back(AudioEvent{emote_voice_sound(kind, vtype), v->pixel_x, v->pixel_y, 1, 255});
                impl_->audio_queue_.push_back(AudioEvent{emote_sfx_sound(kind), v->pixel_x, v->pixel_y, 1, 180});
                res.ack_ant = voice_ant;
            }
            res.status = Status::Applied;
            return res;
        }
        case CommandType::Hatch:
            res.hatch_result = static_cast<uint8_t>(try_hatch(cmd.issuer, AntType::Worker, false));
            res.status = Status::Applied;
            return res;
        case CommandType::AllianceInvite:
            if (!valid_other(cmd)) {
                res.status = Status::RejectedMalformed;
                return res;
            }
            propose_alliance(cmd.issuer, cmd.other_player);
            res.status = Status::Applied;
            return res;
        case CommandType::AllianceAccept:
        case CommandType::AllianceDeny: {
            if (!valid_other(cmd)) {
                res.status = Status::RejectedMalformed;
                return res;
            }
            const AllianceInvite& invite = impl_->stats_.get_pending_invite(cmd.issuer);
            if (!invite.active || invite.from_player != cmd.other_player) {      // there is no such invitation to answer
                res.status = Status::RejectedNotAllowed;
                return res;
            }
            if (cmd.type == CommandType::AllianceAccept) accept_alliance(cmd.issuer, cmd.other_player);
            else deny_alliance(cmd.issuer, cmd.other_player);
            res.status = Status::Applied;
            return res;
        }
        case CommandType::AllianceWithdraw:
            if (!valid_other(cmd)) {
                res.status = Status::RejectedMalformed;
                return res;
            }
            withdraw_alliance_offer(cmd.issuer, cmd.other_player);
            res.status = Status::Applied;
            return res;
        case CommandType::AllianceBreak:
            break_alliance(cmd.issuer);
            res.status = Status::Applied;
            return res;
        case CommandType::Quit:                                  // the issuer confirmed the quit dialog (FUN_0101453f)
            quit_player(cmd.issuer);
            res.status = Status::Applied;
            return res;
        case CommandType::Drop:                                  // system command of the sequencer (a peer left or fell silent)
            drop_player(cmd.issuer);
            res.status = Status::Applied;
            return res;
        default:
            break;
    }
    res.status = Status::RejectedMalformed;
    return res;
}

// ---- Ctrl+1 .. Ctrl+4 emotes (Issue #422) ------------------------------------------------------------------------------------------------
// Cosmetic only: no rule reads the emote fields and the state hash leaves them out, so an emote can never change the outcome of a match. It plays on an
// idle ant (or an idle swimmer afloat) that is not in its 0.4 s cooldown, and ends the moment the ant stops being idle or loses hp.


bool SimulationEngine::start_emote(uint32_t ant_id, EmoteKind kind) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (a == nullptr || kind == EmoteKind::None || a->emote_cooldown_ticks > 0 || !ant_can_emote(*a)) return false;
    a->emote_kind = static_cast<uint8_t>(kind);
    a->emote_ticks_total = emote_duration_ticks(kind);
    a->emote_ticks_left = a->emote_ticks_total;
    a->emote_hp = a->hp;
    a->emote_cooldown_ticks = kEmoteCooldownTicks;
    return true;
}

void SimulationEngine::cancel_emote(uint32_t ant_id) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (a == nullptr) return;
    a->emote_kind = 0;
    a->emote_ticks_left = 0;
    a->emote_ticks_total = 0;
}

void SimulationEngine::tick_emotes() {
    for (auto& ant_ptr : impl_->ants_) {
        AntUnit* a = ant_ptr.get();
        if (a == nullptr) continue;
        if (a->emote_cooldown_ticks > 0) --a->emote_cooldown_ticks;
        if (a->emote_kind == 0) continue;
        if (!ant_can_emote(*a) || a->hp < a->emote_hp || a->emote_ticks_left <= 1) {
            a->emote_kind = 0;
            a->emote_ticks_left = 0;
            a->emote_ticks_total = 0;
        } else {
            --a->emote_ticks_left;
        }
    }
}

// FUN_0100d03b: a team leaves the match (Ants.exe 0x100d03b, docs 5.47). Nothing happens for a team that is not in the match or has already
// dropped (the team's +0x64 flag). The cue plays unless the match is over, the News Flash of string 46 is written, every ant of the team gets
// SetAction(death) (the ants die through the ordinary death and removal), the team's alliance ends and an egg in the incubator is lost (its
// owner is gone, nobody would send the newborn).
void SimulationEngine::drop_player(uint8_t player_id) {
    if (player_id >= MAX_PLAYERS) return;
    const uint8_t bit = static_cast<uint8_t>(1u << player_id);
    if ((impl_->roster_mask_ & bit) == 0 || (impl_->dropped_mask_ & bit) != 0) return;
    impl_->dropped_mask_ = static_cast<uint8_t>(impl_->dropped_mask_ | bit);
    trigger_player_dropout(player_id);
    for (size_t i = 0; i < impl_->ants_.size(); ++i) {
        AntUnit* a = impl_->ants_[i].get();
        if (a == nullptr || a->removed || a->player_id != player_id) continue;
        impl_->set_action(*a, AntUnit::kActionDeath, static_cast<uint8_t>(a->facing), -1, -1, false);
    }
    impl_->stats_.break_alliance(player_id);
    // an offer of the team or to the team is gone with it (the original closes the question and the waiting dialog of a dropped team, FUN_0100c4ed)
    for (uint8_t p = 0; p < MAX_PLAYERS; ++p) {
        const AllianceInvite& invite = impl_->stats_.get_pending_invite(p);
        if (invite.active && (p == player_id || invite.from_player == player_id)) impl_->stats_.clear_pending_invite(p);
    }
    impl_->hatch_[player_id].active = false;
    impl_->world_state_dirty_ = true;
    // The win test of the drop-out (0x100d172): when no team that has not dropped is left besides a team and its ally, that team has won: message 0x12
    // (FUN_010226c5(-1)), the match ends on every machine. Not while the match is already over (+0x4b18 == 3).
    if (impl_->match_state_ != MatchState::GameOver && impl_->drop_leaves_winner()) impl_->handle_game_over();
}

// FUN_0101453f (the quit dialog's Yes, 0x1014544): with exactly one other side left (FUN_0100c5b1) the quitter ends the match with the game-over message
// that names it (FUN_010226c5(own team)): it stays in the match and its row goes last on every results screen. With more sides left it sends the
// drop message (FUN_010235db, handled as a drop-out by every machine) and leaves.
void SimulationEngine::quit_player(uint8_t player_id) {
    if (player_id >= MAX_PLAYERS || (impl_->roster_mask_ & (1u << player_id)) == 0 || is_player_dropped(player_id) ||
        impl_->match_state_ == MatchState::GameOver) {
        return;
    }
    if (impl_->other_sides(player_id) == 1) impl_->handle_game_over(player_id);
    else drop_player(player_id);
}

uint32_t SimulationEngine::other_sides(uint8_t player_id) const {
    return player_id < MAX_PLAYERS ? impl_->other_sides(player_id) : 0u;
}

uint16_t SimulationEngine::quitter() const noexcept {
    return impl_->quitter_;
}

namespace {
// __ftol (0x1034580): the rounding control is set to truncate, `fistp qword` stores a 64-bit integer and the caller takes EAX = its low 32 bits. A value outside
// the 64-bit range and NaN store the "integer indefinite" 0x8000000000000000, whose low half is 0. (A plain cast to int32_t is undefined for such a value and
// differs between x86 and ARM: one community map has flower probabilities of 1e13 and more, which would have made two machines pick different power-ups.)
int32_t ftol_msvc(double v) noexcept {
    if (!(v > -9223372036854775808.0 && v < 9223372036854775808.0)) return 0;
    return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(static_cast<int64_t>(v))));
}
}  // namespace

uint8_t SimulationEngine::pick_dropper_powerup(const std::array<double, 5>& probabilities, uint32_t r) noexcept {
    uint32_t total = 0;                                                     // a 32-bit register: the sum wraps like the original's, without signed overflow
    for (uint8_t i = 0; i < 5; ++i) {
        if (probabilities[i] == 0.0) continue;                              // fcomp [0x1001fb8]: a zero entry is skipped
        total += static_cast<uint32_t>(ftol_msvc(probabilities[i] * 10000.0));   // fmul [0x1001fc0]; _ftol truncates
        if (static_cast<int32_t>(r) < static_cast<int32_t>(total)) return i;
    }
    return 0xFF;
}

bool SimulationEngine::is_player_dropped(uint8_t player_id) const noexcept {
    return player_id < MAX_PLAYERS && (impl_->dropped_mask_ & (1u << player_id)) != 0;
}

// The ant that would acknowledge a group order given now, picked as group_order / issue_group_attack_order pick it (the entries that can take
// the order and are not already carrying it out, the closest first: the exchange sort keeps the first of several equally close ants at the
// front) and only when its order would queue a path: an enemy hill is no goal for anything but a thief (GoTo stops the ant), and a special
// order needs a valid target for the ant's type. Whatever else can refuse the goal later (a blocked tile) is not predicted.
uint32_t SimulationEngine::predict_order_ack(const Command& cmd, uint32_t* needed) const {
    if (needed != nullptr) *needed = 0;
    if (!is_group_order(cmd.type) || cmd.issuer >= MAX_PLAYERS || cmd.ants.empty() || cmd.ants.size() > kMaxCommandAnts ||
        !impl_->grid_.in_bounds(cmd.tile_x, cmd.tile_y) || impl_->match_state_ == MatchState::GameOver ||
        (impl_->roster_mask_ & (1u << cmd.issuer)) == 0 || (impl_->dropped_mask_ & (1u << cmd.issuer)) != 0) {
        return 0;
    }
    const TileCoord target{cmd.tile_x, cmd.tile_y};
    int hill_team = -1;
    for (const auto& ah : impl_->grid_.anthills()) {
        if (target.x >= static_cast<int32_t>(ah.x) && target.x <= static_cast<int32_t>(ah.x) + 3 &&
            target.y >= static_cast<int32_t>(ah.y) && target.y <= static_cast<int32_t>(ah.y) + 3) {
            hill_team = ah.team_id;
            break;
        }
    }
    const AntUnit* best = nullptr;
    uint32_t best_d = 0;
    std::vector<uint32_t> seen;
    for (uint32_t id : cmd.ants) {
        const AntUnit* a = impl_->find_unit(id);
        if (a == nullptr || a->removed || a->player_id != cmd.issuer) continue;
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        if (!impl_->can_take_user_order(*a)) continue;
        if (impl_->group_click_skips(*a, target, cmd.type == CommandType::GroupSpecial, cmd.type == CommandType::GroupAttack)) continue;
        if (needed != nullptr) ++*needed;                                   // this ant needs the order (whatever its GoTo will answer)
        const int32_t dr = std::abs(a->pixel_y / 32 - target.y);
        const int32_t dc = std::abs(a->pixel_x / 32 - target.x);
        const uint32_t d = static_cast<uint32_t>(std::max(dr, dc)) << 4;
        if (best == nullptr || d < best_d) {
            best = a;
            best_d = d;
        }
    }
    if (best == nullptr) return 0;
    // GoTo: stop_sync, no path. The ant's OWN type decides here (cmp word ptr [esi + 0x54], 3 at 0x101fcb7): the workers of a level whose default type is Thief cannot raid
    if (hill_team >= 0 && hill_team != best->player_id && best->type != AntType::Thief) return 0;
    if (hill_team >= 0 && impl_->hill_closed()) return 0;      // 187 now: an ant cannot enter its hill and a thief cannot raid one, GoTo refuses both
    // Only the ability types can refuse the target: a worker, combat ant or thief keeps its order 0 and simply walks to the tile (the classification asks the getter, 0x10206bb)
    const AntType kind = impl_->type_of(*best);
    if (cmd.type == CommandType::GroupSpecial && (kind == AntType::Bomber || kind == AntType::Fire || kind == AntType::Swimmer) &&
        hill_team < 0 && !is_special_target_valid(kind, target, false, best->player_id)) {
        return 0;
    }
    return best->id;
}

}  // namespace ants::sim
