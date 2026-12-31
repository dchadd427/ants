#include "ants_ai/bot_trace.hpp"

#include <cstdio>
#include <fstream>

#include "ants_ai/bot.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::ai {

namespace {

void append_json_string(std::string& out, const char* text) {
    out.push_back('"');
    if (text != nullptr) {
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p != 0; ++p) {
            const unsigned char c = *p;
            if (c == '"') out += "\\\"";
            else if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else if (c < 0x20u) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

void append_ants_array(std::string& out, const std::vector<uint32_t>& ants) {
    out.push_back('[');
    for (size_t i = 0; i < ants.size(); ++i) {
        if (i != 0) out.push_back(',');
        out += std::to_string(ants[i]);
    }
    out.push_back(']');
}

}  // namespace

struct FileBotTraceSink::Impl {
    std::ofstream out;
};

FileBotTraceSink::FileBotTraceSink() : impl_(std::make_unique<Impl>()) {}

FileBotTraceSink::FileBotTraceSink(const std::string& path) : impl_(std::make_unique<Impl>()) { open(path); }

FileBotTraceSink::~FileBotTraceSink() { close(); }

bool FileBotTraceSink::ok() const noexcept { return impl_ && impl_->out.is_open() && !impl_->out.fail(); }

bool FileBotTraceSink::open(const std::string& path) {
    close();
    error_.clear();
    lines_written_ = 0;
    if (path.empty()) {
        error_ = "empty trace path";
        return false;
    }
    if (!impl_) impl_ = std::make_unique<Impl>();
    impl_->out.open(path, std::ios::binary | std::ios::trunc);
    if (!impl_->out.is_open()) {
        error_ = "cannot open trace file '" + path + "'";
        return false;
    }
    return true;
}

void FileBotTraceSink::close() {
    if (impl_ && impl_->out.is_open()) {
        impl_->out.flush();
        impl_->out.close();
    }
}

void FileBotTraceSink::write_line(std::string_view json_line) {
    if (!impl_ || !impl_->out.is_open() || impl_->out.fail()) return;
    impl_->out.write(json_line.data(), static_cast<std::streamsize>(json_line.size()));
    impl_->out.put('\n');
    if (!impl_->out.fail()) ++lines_written_;
}

const char* bot_trace_task_name(uint32_t task_id) noexcept {
    switch (task_id) {
        case 0: return "none";
        case 1: return "harvest";
        case 2: return "fight";
        case 3: return "aid";
        case 4: return "walls";
        case 5: return "powerups";
        case 6: return "raids";
        case 7: return "guard";
        case 8: return "strike";
        case 9: return "bombs";
        case 10: return "hatch";
        case 11: return "gate";
        case 12: return "harass";
        case 13: return "sabotage";
        case 14: return "islands";
        case 15: return "expedition";
        case 16: return "ferry";
        case 17: return "mines";
        case 18: return "rush";
        case 19: return "gate_goals";
        case 20: return "field";
        case 21: return "brawl";
        case 22: return "opportunity";
        case 23: return "heal";
        case 24: return "miner_flight";
        case 25: return "flower_link";
        case 26: return "thief_guard";
        case 27: return "swarm";
        case 28: return "plugs";
        case 29: return "free_thief";
        case 30: return "head_on";
        case 31: return "contact";
        case 32: return "idle_jobs";
        case 33: return "power_stand";
        case 34: return "fight_plan";
        case 35: return "strip";
        case 36: return "explore";
        case 37: return "hazard_safety";
        case 38: return "retreat";
        case 39: return "survival";
        case 40: return "ring_block";
        default: return "other";
    }
}

const char* bot_trace_cmd_name(sim::CommandType type) noexcept {
    switch (type) {
        case sim::CommandType::None: return "none";
        case sim::CommandType::GroupMove: return "move";
        case sim::CommandType::GroupAttack: return "attack";
        case sim::CommandType::GroupSpecial: return "special";
        case sim::CommandType::Stop: return "stop";
        case sim::CommandType::Hatch: return "hatch";
        case sim::CommandType::AllianceInvite: return "alliance_invite";
        case sim::CommandType::AllianceAccept: return "alliance_accept";
        case sim::CommandType::AllianceDeny: return "alliance_deny";
        case sim::CommandType::AllianceWithdraw: return "alliance_withdraw";
        case sim::CommandType::AllianceBreak: return "alliance_break";
        case sim::CommandType::Quit: return "quit";
        case sim::CommandType::SetRallyPoint: return "rally";
        case sim::CommandType::SetQueuePoint: return "queue";
        case sim::CommandType::Drop: return "drop";
    }
    return "unknown";
}

const char* bot_trace_ant_type_name(sim::AntType type) noexcept {
    switch (type) {
        case sim::AntType::Worker: return "worker";
        case sim::AntType::Bomber: return "bomber";
        case sim::AntType::Fire: return "fire";
        case sim::AntType::Thief: return "thief";
        case sim::AntType::Combat: return "combat";
        case sim::AntType::Swimmer: return "swimmer";
    }
    return "worker";
}

const char* bot_trace_priority_name(uint8_t priority) noexcept {
    switch (priority) {
        case 0: return "background";
        case 1: return "normal";
        case 2: return "urgent";
        default: return "normal";
    }
}

const char* bot_trace_filter_reason(const sim::SimulationEngine& sim, uint8_t seat, const Intent& in) {
    using sim::CommandType;
    const sim::Command& c = in.command;
    if (!sim::is_client_command(c.type) || c.type == CommandType::Quit) return "invalid_type";
    if (sim::has_ant_list(c.type)) {
        if (c.ants.empty() || c.ants.size() > sim::kMaxCommandAnts) return "ant_list_size";
    } else if (!c.ants.empty()) {
        return "unexpected_ants";
    }
    if (c.type == CommandType::GroupSpecial && c.ants.size() != 1) return "special_single_ant";
    if (in.pickup && (c.type != CommandType::GroupMove || c.ants.size() != 1)) return "pickup_shape";
    if (in.volley && (c.type != CommandType::GroupMove || c.ants.size() != 1 || in.pickup || in.chain != 0 || in.follow_up)) return "volley_shape";
    if (sim::is_group_order(c.type)) {
        if (!sim.grid().in_bounds(c.tile_x, c.tile_y)) return "out_of_bounds";
        const sim::TileCoord tile{c.tile_x, c.tile_y};
        if (!sim.own_hill_enterable()) {
            for (const assets::AnthillSpawn& hill : sim.grid().anthills()) {
                if (hill.team_id == seat && tile.x >= static_cast<int32_t>(hill.x) && tile.x <= static_cast<int32_t>(hill.x) + 3 && tile.y >= static_cast<int32_t>(hill.y) && tile.y <= static_cast<int32_t>(hill.y) + 3) return "own_hill_187";
            }
        }
        const bool powerup = sim.grid().has_powerup_at(tile);
        if (in.pickup && !powerup) return "no_powerup";
        if (powerup && !in.pickup) return "powerup_without_pickup";
        if (c.type == CommandType::GroupSpecial) {
            for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
                if (a.tile_x == c.tile_x && a.tile_y == c.tile_y) return "special_occupied";
            }
        }
        if (c.type == CommandType::GroupAttack) {
            const uint8_t ally = sim.get_ally_id(seat);
            bool foreign = false;
            for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
                if (a.tile_x != c.tile_x || a.tile_y != c.tile_y || a.player_id == seat) continue;
                if (a.hp == 0 || a.state == sim::UnitState::Dead || a.state == sim::UnitState::Drowning) continue;
                if (a.player_id == ally && ally < sim::MAX_PLAYERS) return "attack_ally";
                foreign = true;
            }
            if (!foreign) return "attack_no_enemy";
            for (const assets::AnthillSpawn& hill : sim.grid().anthills()) {
                if (tile.x >= static_cast<int32_t>(hill.x) && tile.x <= static_cast<int32_t>(hill.x) + 3 && tile.y >= static_cast<int32_t>(hill.y) && tile.y <= static_cast<int32_t>(hill.y) + 3) return "attack_on_hill";
            }
        }
    }
    switch (c.type) {
        case CommandType::AllianceInvite:
        case CommandType::AllianceAccept:
        case CommandType::AllianceDeny:
        case CommandType::AllianceWithdraw: {
            const uint8_t other = c.other_player;
            if (other >= sim::MAX_PLAYERS || other == seat || ((static_cast<unsigned>(sim.roster_mask()) >> other) & 1u) == 0 || sim.is_player_dropped(other)) return "alliance_target";
            const sim::WorldState& ws = sim.get_world_state();
            if (c.type == CommandType::AllianceInvite) return "ok";
            if (c.type == CommandType::AllianceWithdraw) return ws.pending_invite_from[other] == seat ? "ok" : "alliance_no_offer";
            return ws.pending_invite_from[seat] == other ? "ok" : "alliance_no_invite";
        }
        case CommandType::AllianceBreak:
            return sim.get_ally_id(seat) < sim::MAX_PLAYERS ? "ok" : "alliance_no_ally";
        default:
            return "ok";
    }
}

void emit_bot_trace_look(BotTraceSink& sink, const BotTraceLook& look) {
    std::string out;
    out.reserve(512u + look.ants.size() * 96u + look.proposed.size() * 80u);
    out += "{\"type\":\"look\",\"tick\":";
    out += std::to_string(look.tick);
    out += ",\"seat\":";
    out += std::to_string(static_cast<unsigned>(look.seat));
    out += ",\"kind\":";
    append_json_string(out, look.kind);
    out += ",\"level\":";
    append_json_string(out, look.level);
    out += ",\"style\":";
    append_json_string(out, look.style);
    out += ",\"mode\":";
    append_json_string(out, look.game_mode == sim::GameMode::Kills187 ? "187" : "highest-score");
    out += ",\"score\":";
    out += std::to_string(look.score);
    out += ",\"eggs\":";
    out += std::to_string(look.eggs);
    out += ",\"ticks_left\":";
    out += std::to_string(look.ticks_left);
    out += ",\"surplus\":";
    out += std::to_string(look.surplus);

    out += ",\"phases\":[";
    for (size_t i = 0; i < look.phases.size(); ++i) {
        if (i != 0) out.push_back(',');
        append_json_string(out, look.phases[i]);
    }
    out += "],\"standing\":{\"leader\":";
    out += std::to_string(look.standing.leader);
    out += ",\"leader_score\":";
    out += std::to_string(look.standing.leader_score);
    out += ",\"behind\":";
    out += look.standing.behind ? "true" : "false";
    out += ",\"ahead\":";
    out += look.standing.ahead ? "true" : "false";
    out += ",\"deficit\":";
    out += std::to_string(look.standing.deficit);
    out += ",\"pressure\":";
    out += std::to_string(look.standing.pressure);
    out += ",\"tier\":";
    out += std::to_string(static_cast<unsigned>(look.standing.tier));
    out += ",\"war\":";
    out += std::to_string(static_cast<unsigned>(look.standing.war));
    out += ",\"guard\":";
    out += look.standing.guard ? "true" : "false";
    out += "},\"wants\":{\"bomber\":";
    out += std::to_string(static_cast<unsigned>(look.wants[static_cast<size_t>(sim::AntType::Bomber)]));
    out += ",\"fire\":";
    out += std::to_string(static_cast<unsigned>(look.wants[static_cast<size_t>(sim::AntType::Fire)]));
    out += ",\"thief\":";
    out += std::to_string(static_cast<unsigned>(look.wants[static_cast<size_t>(sim::AntType::Thief)]));
    out += ",\"combat\":";
    out += std::to_string(static_cast<unsigned>(look.wants[static_cast<size_t>(sim::AntType::Combat)]));
    out += ",\"swimmer\":";
    out += std::to_string(static_cast<unsigned>(look.wants[static_cast<size_t>(sim::AntType::Swimmer)]));
    out += "},\"candidates\":{\"wall_keeper\":";
    out += std::to_string(look.candidates.wall_keeper);
    out += ",\"raids_launching\":";
    out += look.candidates.raids_launching ? "true" : "false";
    out += ",\"active_raids\":";
    out += std::to_string(look.candidates.active_raids);
    out += ",\"active_fights\":";
    out += std::to_string(look.candidates.active_fights);
    out += ",\"active_heals\":";
    out += std::to_string(look.candidates.active_heals);
    out += ",\"active_thief_guards\":";
    out += std::to_string(look.candidates.active_thief_guards);
    out += ",\"active_opportunities\":";
    out += std::to_string(look.candidates.active_opportunities);
    out += ",\"fight_plan_engagements\":";
    out += std::to_string(look.candidates.fight_plan_engagements);
    out += ",\"fight_plan_skipped\":";
    out += std::to_string(look.candidates.fight_plan_skipped);
    out += ",\"fight_plan_pulls\":";
    out += std::to_string(look.candidates.fight_plan_pulls);
    out += ",\"low_hp_ants\":";
    out += std::to_string(look.candidates.low_hp_ants);
    out += ",\"retreating_ants\":";
    out += std::to_string(look.candidates.retreating_ants);
    out += "},\"ants\":[";
    for (size_t i = 0; i < look.ants.size(); ++i) {
        const BotTraceAnt& a = look.ants[i];
        if (i != 0) out.push_back(',');
        out += "{\"id\":";
        out += std::to_string(a.id);
        out += ",\"t\":";
        append_json_string(out, bot_trace_ant_type_name(a.type));
        out += ",\"x\":";
        out += std::to_string(a.x);
        out += ",\"y\":";
        out += std::to_string(a.y);
        out += ",\"hp\":";
        out += std::to_string(static_cast<unsigned>(a.hp));
        out += ",\"hold\":";
        out += a.holding ? "true" : "false";
        out += ",\"task\":";
        append_json_string(out, a.task_name);
        out += ",\"prev\":";
        append_json_string(out, a.prev_task_name);
        out += ",\"retreat\":";
        out += a.retreat ? "true" : "false";
        out.push_back('}');
    }
    out += "],\"transitions\":[";
    for (size_t i = 0; i < look.transitions.size(); ++i) {
        const BotTraceTransition& tr = look.transitions[i];
        if (i != 0) out.push_back(',');
        out += "{\"ant\":";
        out += std::to_string(tr.ant_id);
        out += ",\"from\":";
        append_json_string(out, tr.from_task);
        out += ",\"to\":";
        append_json_string(out, tr.to_task);
        out += ",\"hp\":";
        out += std::to_string(static_cast<unsigned>(tr.hp));
        out += ",\"x\":";
        out += std::to_string(tr.x);
        out += ",\"y\":";
        out += std::to_string(tr.y);
        out.push_back('}');
    }
    out += "],\"proposed\":[";
    for (size_t i = 0; i < look.proposed.size(); ++i) {
        const BotTraceIntent& p = look.proposed[i];
        if (i != 0) out.push_back(',');
        out += "{\"cmd\":";
        append_json_string(out, bot_trace_cmd_name(p.type));
        out += ",\"prio\":";
        append_json_string(out, bot_trace_priority_name(p.priority));
        out += ",\"ants\":";
        append_ants_array(out, p.ants);
        out += ",\"x\":";
        out += std::to_string(p.x);
        out += ",\"y\":";
        out += std::to_string(p.y);
        out += ",\"owner\":";
        append_json_string(out, p.owner_task);
        if (p.pickup) out += ",\"pickup\":true";
        if (p.follow_up) out += ",\"follow_up\":true";
        if (p.volley) out += ",\"volley\":true";
        if (p.chain != 0) {
            out += ",\"chain\":";
            out += std::to_string(p.chain);
        }
        out.push_back('}');
    }
    out += "]}";
    sink.write_line(out);
}

void emit_bot_trace_suppress(BotTraceSink& sink, uint64_t tick, uint8_t seat, const char* reason, const sim::Command& cmd) {
    std::string out;
    out.reserve(160u);
    out += "{\"type\":\"suppress\",\"tick\":";
    out += std::to_string(tick);
    out += ",\"seat\":";
    out += std::to_string(static_cast<unsigned>(seat));
    out += ",\"reason\":";
    append_json_string(out, reason);
    out += ",\"cmd\":";
    append_json_string(out, bot_trace_cmd_name(cmd.type));
    out += ",\"ants\":";
    append_ants_array(out, cmd.ants);
    out += ",\"x\":";
    out += std::to_string(cmd.tile_x);
    out += ",\"y\":";
    out += std::to_string(cmd.tile_y);
    out.push_back('}');
    sink.write_line(out);
}

void emit_bot_trace_command(BotTraceSink& sink, uint64_t tick, uint8_t seat, const char* fate, const char* reason, const sim::Command& cmd) {
    std::string out;
    out.reserve(180u);
    out += "{\"type\":\"command\",\"tick\":";
    out += std::to_string(tick);
    out += ",\"seat\":";
    out += std::to_string(static_cast<unsigned>(seat));
    out += ",\"fate\":";
    append_json_string(out, fate);
    out += ",\"reason\":";
    append_json_string(out, reason);
    out += ",\"cmd\":";
    append_json_string(out, bot_trace_cmd_name(cmd.type));
    out += ",\"ants\":";
    append_ants_array(out, cmd.ants);
    out += ",\"x\":";
    out += std::to_string(cmd.tile_x);
    out += ",\"y\":";
    out += std::to_string(cmd.tile_y);
    out.push_back('}');
    sink.write_line(out);
}

void emit_bot_trace_replay_cmd(BotTraceSink& sink, uint64_t tick, uint8_t seat, const char* status, const sim::Command& cmd) {
    std::string out;
    out.reserve(180u);
    out += "{\"type\":\"replay_cmd\",\"tick\":";
    out += std::to_string(tick);
    out += ",\"seat\":";
    out += std::to_string(static_cast<unsigned>(seat));
    out += ",\"status\":";
    append_json_string(out, status);
    out += ",\"cmd\":";
    append_json_string(out, bot_trace_cmd_name(cmd.type));
    out += ",\"ants\":";
    append_ants_array(out, cmd.ants);
    out += ",\"x\":";
    out += std::to_string(cmd.tile_x);
    out += ",\"y\":";
    out += std::to_string(cmd.tile_y);
    out.push_back('}');
    sink.write_line(out);
}

void emit_bot_trace_decision(BotTraceSink& sink, const BotTraceDecision& d) {
    std::string out;
    out.reserve(320u);
    out += "{\"type\":\"decision\",\"tick\":";
    out += std::to_string(d.tick);
    out += ",\"seat\":";
    out += std::to_string(static_cast<unsigned>(d.seat));
    out += ",\"step\":";
    append_json_string(out, d.step);
    out += ",\"outcome\":";
    append_json_string(out, d.outcome);
    out += ",\"reason\":";
    append_json_string(out, d.reason);
    out += ",\"cmd\":";
    append_json_string(out, bot_trace_cmd_name(d.type));
    out += ",\"x\":";
    out += std::to_string(d.x);
    out += ",\"y\":";
    out += std::to_string(d.y);
    out += ",\"proposed\":";
    append_ants_array(out, d.proposed);
    out += ",\"admitted\":";
    append_ants_array(out, d.admitted);
    out += ",\"priority\":";
    append_json_string(out, bot_trace_priority_name(d.priority));
    out += d.follow_up ? ",\"follow_up\":true" : ",\"follow_up\":false";
    out += d.volley ? ",\"volley\":true" : ",\"volley\":false";
    out += ",\"chain\":";
    out += std::to_string(d.chain);
    out += d.pickup ? ",\"pickup\":true" : ",\"pickup\":false";
    out += ",\"pickup_path\":";
    append_json_string(out, d.pickup_path);
    out += ",\"interrupt_reason\":";
    append_json_string(out, d.interrupt_reason != nullptr ? d.interrupt_reason : "none");
    out += d.detoured ? ",\"detoured\":true" : ",\"detoured\":false";
    out += ",\"defend_until\":";
    out += std::to_string(d.defend_until);
    out += d.defending ? ",\"defending\":true" : ",\"defending\":false";
    out.push_back('}');
    sink.write_line(out);
}

}  // namespace ants::ai
