// Issue #422: Ctrl+1 .. Ctrl+4 selected-ant emotes and taunts.
//
// Covers the whole chain: the wire form of CommandType::Emote, the deterministic sim (every kind starts on idle ants of all six classes, expires on time, is cosmetic: it never
// changes the state hash and any order or damage ends it at once with no delay), the HUD's key dispatch (fresh Ctrl+digit only, idle own ants only, 0.4 s throttle, no clash with
// the hotkeys or the replay's digits), the procedural 3D pose and the overhead cue of the 3D VFX collector.
#include "pointer_model_fixtures.hpp"

#include "ants_app/hotkeys.hpp"
#include "ants_app/render3d/emote_pose_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_net/sequencer.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/emote.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using ants::sim::CommandType;
using ants::sim::EmoteKind;

namespace {

constexpr AntType kAllTypes[6] = {AntType::Worker, AntType::Bomber, AntType::Fire, AntType::Thief, AntType::Combat, AntType::Swimmer};

sim::Command emote_cmd(uint8_t issuer, uint8_t kind, std::vector<uint32_t> ants) {
    sim::Command c;
    c.type = CommandType::Emote;
    c.issuer = issuer;
    c.other_player = kind;
    c.ants = std::move(ants);
    return c;
}

const sim::AntSnapshot* snap(sim::SimulationEngine& s, uint32_t id) {
    for (const auto& a : s.get_world_state().ants) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

uint8_t kind_of(sim::SimulationEngine& s, uint32_t id) {
    const sim::AntSnapshot* a = snap(s, id);
    return a != nullptr ? a->emote_kind : uint8_t{255};
}

void test_wire() {
    g_group = "wire";
    std::printf("[wire] Emote is a client command with an ant list; Drop is still the system command 12\n");
    check(static_cast<uint8_t>(CommandType::Drop) == 12 && static_cast<uint8_t>(CommandType::Emote) == 13 && CommandType::Last == CommandType::Emote, "Drop stays 12, Emote is 13 and the last type");
    check(sim::is_client_command(CommandType::Emote), "a client may send an Emote");
    check(!sim::is_client_command(CommandType::Drop) && !sim::is_client_command(CommandType::None), "Drop and None are still not client commands");
    check(sim::has_ant_list(CommandType::Emote), "an Emote carries ants");
    const sim::Command c = emote_cmd(2, 3, {7, 9, 11});
    std::vector<uint8_t> bytes;
    sim::encode(c, bytes);
    check(bytes.size() == sim::encoded_size(c) && bytes[0] == 13, "the wire form is the 8-byte header plus 4 bytes per ant, type 13");
    sim::Command back;
    size_t used = 0;
    check(sim::decode(bytes.data(), bytes.size(), back, &used) == sim::DecodeError::None && back == c && used == bytes.size(), "an Emote decodes to what was sent (the kind rides in other_player)");
    const sim::Command empty = emote_cmd(0, 1, {});
    std::vector<uint8_t> eb;
    sim::encode(empty, eb);
    sim::Command junk;
    check(sim::decode(eb.data(), eb.size(), junk) == sim::DecodeError::BadCount, "an Emote with no ants is refused by the decoder");
    bytes[0] = 14;
    check(sim::decode(bytes.data(), bytes.size(), junk) == sim::DecodeError::UnknownType, "type 14 is still unknown");
    // the sequencer takes it from a client and charges it like an order
    net::Sequencer seq{net::Sequencer::Config{}};
    seq.set_active(0, true);
    check(seq.submit_checked(0, emote_cmd(0, 2, {1}), 0) == net::Submit::Queued, "the sequencer queues a client's Emote");
}

void test_kinds_and_expiry() {
    g_group = "kinds";
    std::printf("[kinds] all four emotes start on idle ants of every class and expire on time\n");
    for (uint8_t kind = 1; kind <= 4; ++kind) {
        Fixture f;
        std::vector<uint32_t> ids;
        for (int i = 0; i < 6; ++i) ids.push_back(f.spawn(0, kAllTypes[i], 10 + 2 * i, 10));
        f.settle();
        const sim::CommandResult r = f.sim.apply_command(emote_cmd(0, kind, ids));
        check(r.status == sim::CommandResult::Status::Applied && r.ants_ordered == 6u, "emote " + std::to_string(kind) + " starts on all six idle classes");
        check(r.ack_ant != 0u, "one ant carries the cue");
        f.sim.tick();
        bool all = true;
        for (uint32_t id : ids) all = all && kind_of(f.sim, id) == kind;
        check(all, "emote " + std::to_string(kind) + " shows on every ant after a tick");
        const uint16_t total = sim::emote_duration_ticks(static_cast<EmoteKind>(kind));
        const sim::AntSnapshot* s0 = snap(f.sim, ids[0]);
        check(s0 != nullptr && s0->emote_elapsed_ticks == 1u, "the snapshot counts the elapsed ticks");
        for (uint16_t t = 1; t + 1 < total; ++t) f.sim.tick();
        check(kind_of(f.sim, ids[0]) == kind, "still playing one tick before its end");
        f.sim.tick();
        check(kind_of(f.sim, ids[0]) == 0u, "over after exactly " + std::to_string(total) + " ticks");
    }
}

void test_cosmetic_and_deterministic() {
    g_group = "hash";
    std::printf("[hash] an emote never changes the state hash, and two engines agree\n");
    auto build = [](sim::SimulationEngine& s, std::vector<uint32_t>& ids) {
        s.init_test_world(60, 60, 7, 600000);
        for (int i = 0; i < 6; ++i) ids.push_back(s.spawn_unit(0, kAllTypes[i], TileCoord{10 + 2 * i, 10}));
        s.spawn_unit(1, AntType::Combat, TileCoord{30, 30});
    };
    sim::SimulationEngine a, b, c;
    std::vector<uint32_t> ia, ib, ic;
    build(a, ia);
    build(b, ib);
    build(c, ic);
    bool same = true;
    for (uint32_t t = 0; t < 140; ++t) {
        if (t == 5) { (void)a.apply_command(emote_cmd(0, 4, ia)); (void)b.apply_command(emote_cmd(0, 4, ib)); }
        if (t == 60) { (void)a.apply_command(emote_cmd(0, 3, ia)); (void)b.apply_command(emote_cmd(0, 3, ib)); }
        a.tick(); b.tick(); c.tick();
        same = same && a.state_hash() == b.state_hash() && a.state_hash() == c.state_hash();
    }
    check(same, "state_hash is identical with and without emotes on every tick");
}

void test_cancel() {
    g_group = "cancel";
    std::printf("[cancel] any order or damage ends an emote at once and costs the ant nothing\n");
    struct Order { const char* name; CommandType type; };
    const Order orders[] = {{"move", CommandType::GroupMove}, {"attack", CommandType::GroupAttack}, {"ability", CommandType::GroupSpecial}, {"stop", CommandType::Stop}};
    for (const Order& o : orders) {
        // control engine: the order alone; test engine: emote first, then the same order
        sim::SimulationEngine ctl, emo;
        uint32_t cid = 0, eid = 0;
        for (auto* s : {&ctl, &emo}) {
            s->init_test_world(60, 60, 3, 600000);
            const uint32_t id = s->spawn_unit(0, AntType::Combat, TileCoord{10, 10});
            (s == &ctl ? cid : eid) = id;
        }
        ctl.tick(); emo.tick();
        (void)emo.apply_command(emote_cmd(0, 4, {eid}));
        emo.tick();
        check(kind_of(emo, eid) == 4u, std::string("dancing before the ") + o.name);
        sim::Command order;
        order.type = o.type;
        order.issuer = 0;
        order.tile_x = 20;
        order.tile_y = 12;
        order.ants = {eid};
        sim::Command order_c = order;
        order_c.ants = {cid};
        (void)emo.apply_command(order);
        (void)ctl.apply_command(order_c);
        check(emo.get_unit(eid).emote_kind == 0u, std::string("the ") + o.name + " order ends the emote in the same call");
        bool identical = true;
        for (int t = 0; t < 60; ++t) {
            emo.tick(); ctl.tick();
            const auto& ue = emo.get_unit(eid);
            const auto& uc = ctl.get_unit(cid);
            identical = identical && ue.pixel_x == uc.pixel_x && ue.pixel_y == uc.pixel_y && ue.state == uc.state && ue.hp == uc.hp;
        }
        check(identical, std::string("after the ") + o.name + " the ant moves and acts exactly as without the emote (no delay)");
    }
    {   // damage
        Fixture f;
        const uint32_t id = f.spawn(0, AntType::Worker, 12, 12);
        f.settle();
        (void)f.sim.apply_command(emote_cmd(0, 2, {id}));
        f.sim.tick();
        check(kind_of(f.sim, id) == 2u, "cheering");
        f.sim.get_unit(id).hp = static_cast<uint16_t>(f.sim.get_unit(id).hp - 1);       // a hit
        f.sim.tick();
        check(kind_of(f.sim, id) == 0u, "damage ends the emote on the next tick");
    }
    {   // an ant that starts walking by itself (not idle any more)
        Fixture f;
        const uint32_t id = f.spawn(0, AntType::Worker, 12, 12);
        f.settle();
        (void)f.sim.apply_command(emote_cmd(0, 1, {id}));
        f.sim.tick();
        f.sim.issue_move_order(id, TileCoord{20, 12});
        f.sim.tick();
        f.sim.tick();
        check(kind_of(f.sim, id) == 0u, "a walking ant is not emoting");
        check(f.sim.apply_command(emote_cmd(0, 1, {id})).ants_ordered == 0u || f.sim.get_unit(id).state == sim::UnitState::Idle, "a walking ant refuses a new emote");
    }
}

void test_throttle_and_validation() {
    g_group = "rules";
    std::printf("[rules] cooldown, ownership and validation\n");
    Fixture f;
    const uint32_t mine = f.spawn(0, AntType::Thief, 10, 10);
    const uint32_t foe = f.spawn(1, AntType::Thief, 14, 10);
    f.settle();
    check(f.sim.apply_command(emote_cmd(0, 1, {mine})).ants_ordered == 1u, "the first emote plays");
    check(f.sim.apply_command(emote_cmd(0, 2, {mine})).ants_ordered == 0u, "a second command inside the 0.4 s cooldown is ignored");
    check(kind_of(f.sim, mine) == 1u || f.sim.get_unit(mine).emote_kind == 1u, "...and the running emote is left alone");
    for (uint16_t t = 0; t < sim::kEmoteCooldownTicks; ++t) f.sim.tick();
    check(f.sim.apply_command(emote_cmd(0, 2, {mine})).ants_ordered == 1u, "after 0.4 s a new emote may start (and replaces the old one)");
    check(f.sim.get_unit(mine).emote_kind == 2u, "it is the new kind");
    check(f.sim.apply_command(emote_cmd(0, 3, {foe})).status == sim::CommandResult::Status::Ignored && f.sim.get_unit(foe).emote_kind == 0u, "an enemy's ant cannot be made to emote");
    check(f.sim.apply_command(emote_cmd(0, 0, {mine})).status == sim::CommandResult::Status::RejectedMalformed, "kind 0 is refused");
    check(f.sim.apply_command(emote_cmd(0, 5, {mine})).status == sim::CommandResult::Status::RejectedMalformed, "kind 5 is refused");
    check(f.sim.apply_command(emote_cmd(0, 1, {})).status == sim::CommandResult::Status::RejectedMalformed, "an empty list is refused");
    check(f.sim.apply_command(emote_cmd(9, 1, {mine})).status == sim::CommandResult::Status::RejectedIssuer, "a seat outside the match has no voice");
    bool has_vo = false;
    bool has_sfx = false;
    for (const auto& e : f.sim.poll_audio_events()) {
        has_vo = has_vo || e.sound_id == sim::SoundID::VoThiefEmote1 || e.sound_id == sim::SoundID::VoThiefEmote2;
        has_sfx = has_sfx || e.sound_id == sim::SoundID::EmoteWave || e.sound_id == sim::SoundID::EmoteCheer;
    }
    check(has_vo && has_sfx, "the emote queued its per-class Vo<Class>Emote1..4 bark and EmoteWave..EmoteDance SFX");
}

void test_hud_keys() {
    g_group = "keys";
    std::printf("[keys] Ctrl+1 .. Ctrl+4 reach the selected idle ants, nothing else does\n");
    static uint32_t now = 1000;
    auto clock = []() -> uint32_t { return now; };
    Fixture f;
    f.hud.set_ticks_function(clock);
    RecordingSink sink(f.sim);
    f.hud.set_command_sink(&sink);
    (void)f.spawn(0, AntType::Worker, 10, 10);
    (void)f.spawn(0, AntType::Combat, 12, 10);
    const uint32_t walker = f.spawn(0, AntType::Thief, 14, 10);
    f.settle();
    f.sim.issue_move_order(walker, TileCoord{30, 30});
    f.sim.tick();
    f.hud.select_ants_in_rect(0, 0, 60 * 32, 60 * 32, f.world(), false, nullptr);
    auto key = [&](int32_t k, uint16_t mod, bool repeat = false) { return f.hud.handle_key_down(k, f.sim, f.cam, mod, repeat); };
    auto emotes = [&]() { size_t n = 0; for (const auto& c : sink.log) n += c.type == CommandType::Emote ? 1u : 0u; return n; };
    for (uint8_t k = 1; k <= 4; ++k) {
        now += 1000;
        sink.log.clear();
        check(key('0' + k, SDL_KMOD_CTRL), "Ctrl+" + std::to_string(k) + " is taken by the HUD");
        check(emotes() == 1u, "Ctrl+" + std::to_string(k) + " sends one Emote");
        if (emotes() == 1u) {
            const sim::Command& c = sink.log.back();
            check(c.other_player == k && c.issuer == 0u, "kind " + std::to_string(k) + " from the local seat");
            check(std::find(c.ants.begin(), c.ants.end(), walker) == c.ants.end() && c.ants.size() == 2u, "only the idle selected ants are named, the walker is left out");
        }
    }
    now += 1000;
    sink.log.clear();
    check(key(SDLK_KP_3, SDL_KMOD_CTRL) && emotes() == 1u && sink.log.back().other_player == 3u, "the keypad digits work too");
    now += 1000;
    sink.log.clear();
    (void)key('2', SDL_KMOD_CTRL, true);
    check(emotes() == 0u, "a held key (repeat) sends nothing");
    (void)key('2', SDL_KMOD_CTRL);
    check(emotes() == 1u, "a fresh press sends one");
    now += 399;
    (void)key('3', SDL_KMOD_CTRL);
    check(emotes() == 1u, "a second press inside 0.4 s is throttled");
    now += 2;
    (void)key('3', SDL_KMOD_CTRL);
    check(emotes() == 2u, "and goes through after 0.4 s");
    sink.log.clear();
    now += 1000;
    (void)key('1', 0);                                                  // (a plain digit is chat text, as before)
    (void)key('4', SDL_KMOD_SHIFT);
    check(emotes() == 0u, "plain and Shift digits send no emote (they stay the replay's)");
    (void)key('1', SDL_KMOD_CTRL | SDL_KMOD_ALT);
    (void)key('1', SDL_KMOD_CTRL | SDL_KMOD_SHIFT);
    (void)key('5', SDL_KMOD_CTRL);
    (void)key('0', SDL_KMOD_CTRL);
    check(emotes() == 0u, "Ctrl+Alt, Ctrl+Shift, Ctrl+5 and Ctrl+0 are not emotes");
    f.hud.clear_selection();
    (void)key('1', SDL_KMOD_CTRL);
    check(emotes() == 0u, "nothing selected: nothing sent");
    f.hud.select_ant(walker, false);
    (void)key('1', SDL_KMOD_CTRL);
    check(emotes() == 0u, "only a walking ant selected: nothing sent (an emote never queues behind an order)");
    {   // no hotkey of the game sits on Ctrl+1..4, and none of the plain digits is bound
        bool clash = false;
        for (size_t i = 0; i < ants::app::kHotkeyActionCount; ++i) {
            const auto chord = ants::app::HotkeyMap::default_chord(static_cast<ants::app::HotkeyAction>(i));
            if (chord.key >= '1' && chord.key <= '4' && chord.ctrl) clash = true;
        }
        check(!clash, "no default hotkey is Ctrl+1 .. Ctrl+4");
    }
}

void test_pose() {
    g_group = "pose";
    std::printf("[pose] the procedural 3D motion is neutral at both ends, alive in between and different per class\n");
    using ants::app::render3d::eval_emote_pose;
    using ants::app::render3d::EmotePose;
    for (uint8_t k = 1; k <= 4; ++k) {
        for (AntType t : kAllTypes) {
            const float dur = static_cast<float>(sim::emote_duration_ticks(static_cast<EmoteKind>(k))) * 0.05f;
            const EmotePose p0 = eval_emote_pose(static_cast<EmoteKind>(k), t, 0.0f);
            const EmotePose p1 = eval_emote_pose(static_cast<EmoteKind>(k), t, dur);
            const EmotePose pe = eval_emote_pose(static_cast<EmoteKind>(k), t, dur - 0.02f);
            check(p0.yaw == 0.0f && p0.hop == 0.0f && p0.scale_mul == 1.0f && p0.clip_u == 0.0f &&
                  p1.yaw == 0.0f && p1.hop == 0.0f && p1.scale_mul == 1.0f && p1.clip_u == 0.0f, "neutral outside the emote");
            float peak = 0.0f;
            bool finite = true;
            for (float t_s = 0.0f; t_s < dur; t_s += 0.01f) {
                const EmotePose p = eval_emote_pose(static_cast<EmoteKind>(k), t, t_s);
                peak = std::max({peak, std::fabs(p.yaw), std::fabs(p.pitch), std::fabs(p.roll), p.hop});
                finite = finite && std::isfinite(p.yaw) && std::isfinite(p.pitch) && std::isfinite(p.roll) && std::isfinite(p.hop) &&
                         std::isfinite(p.scale_mul) && std::isfinite(p.clip_u) && p.hop >= 0.0f && p.clip_u >= 0.0f && p.clip_u <= 1.0f &&
                         p.scale_mul > 0.8f && p.scale_mul < 1.2f;
            }
            check(peak > 0.12f && finite, "emote " + std::to_string(k) + " moves the body and stays bounded for class " + std::to_string(static_cast<int>(t)));
            check(std::fabs(pe.pitch) < 0.05f && std::fabs(pe.roll) < 0.05f && pe.hop < 0.1f && pe.clip_u < 0.08f, "the last frame has eased back to the idle pose");
        }
    }
    // the taunt is class flavoured: six different motions
    int distinct = 0;
    std::vector<std::array<float, 3>> seen;
    for (AntType t : kAllTypes) {
        const EmotePose p = eval_emote_pose(EmoteKind::Taunt, t, 0.9f);
        const std::array<float, 3> v{p.yaw, p.pitch, p.roll};
        bool dup = false;
        for (const auto& s : seen) dup = dup || (std::fabs(s[0] - v[0]) < 1e-3f && std::fabs(s[1] - v[1]) < 1e-3f && std::fabs(s[2] - v[2]) < 1e-3f);
        if (!dup) ++distinct;
        seen.push_back(v);
    }
    check(distinct == 6, "the six classes taunt differently");
    const EmotePose spin_end = eval_emote_pose(EmoteKind::Dance, AntType::Worker, 2.84f);
    check(std::fabs(std::remainder(spin_end.yaw, 6.2831853f)) < 0.2f, "the dance's spin lands back at its heading");
}

void test_vfx_cue() {
    g_group = "vfx";
    std::printf("[vfx] emotes never spam bright additive bloom blobs; Ctrl+3 emits only crisp physical class-trait accents\n");
    ants::app::SceneList scene{};
    scene.map_width = 32u;
    scene.map_height = 32u;
    ants::app::SceneAnt quiet{};
    quiet.id = 5u;
    quiet.draw_x = 10 * 32 + 16;
    quiet.draw_y = 10 * 32 + 16;
    scene.ants.push_back(quiet);

    ants::app::render3d::VfxFrameData none{};
    ants::app::render3d::collect_vfx_frame(scene, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, nullptr, nullptr, none, false);
    check(none.counts.emotes == 0u && none.additive_billboards.empty() && none.alpha_billboards.empty(), "no emote, no cue");

    // Ctrl+1 (Wave), Ctrl+2 (Cheer), and Ctrl+4 (Dance) use pure 3D body animation with zero bright light blobs
    for (uint8_t k : {uint8_t{1}, uint8_t{2}, uint8_t{4}}) {
        scene.ants.clear();
        ants::app::SceneAnt a = quiet;
        a.emote_kind = k;
        a.emote_elapsed_ticks = 10;
        scene.ants.push_back(a);
        ants::app::render3d::VfxFrameData v{};
        ants::app::render3d::collect_vfx_frame(scene, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, nullptr, nullptr, v, false);
        check(v.counts.emotes == 1u && v.additive_billboards.empty() && v.additive_discs.empty() && v.glows.empty(),
              "emote " + std::to_string(k) + " is counted and emits zero bright additive blobs or ground glows");
    }

    // Ctrl+3 class taunt: crisp physical accents only on Fire/Bomber/Swimmer, zero light spots on Combat/Thief/Worker
    auto collect_taunt = [&](AntType t) {
        scene.ants.clear();
        ants::app::SceneAnt a = quiet;
        a.type = t;
        a.raw_type = t;
        a.facing = 4u;
        a.emote_kind = 3u;
        a.emote_elapsed_ticks = 15u;
        scene.ants.push_back(a);
        ants::app::render3d::VfxFrameData v{};
        ants::app::render3d::collect_vfx_frame(scene, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, nullptr, nullptr, v, false);
        return v;
    };

    const auto v_fire = collect_taunt(AntType::Fire);
    bool has_candle_flame = !v_fire.alpha_billboards.empty();
    bool tight_flame = true;
    for (const auto& b : v_fire.alpha_billboards) {
        tight_flame = tight_flame && std::fabs(b.kind - 0.0f) < 1e-3f && b.size <= 0.12f && b.y > 0.35f && b.y < 0.90f;
    }
    check(has_candle_flame && tight_flame && v_fire.additive_billboards.empty() && v_fire.glows.empty(),
          "Fire Ant Ctrl+3 emits a small tight candle-sized fingertip flame with zero additive bloom halo");

    const auto v_bomber = collect_taunt(AntType::Bomber);
    bool has_pinprick_spark = false;
    bool has_smoke_wisp = false;
    bool at_rucksack_fuse = true;
    for (const auto& b : v_bomber.alpha_billboards) {
        if (std::fabs(b.kind - 3.0f) < 1e-3f && b.size <= 0.05f) has_pinprick_spark = true;
        if (std::fabs(b.kind - 1.0f) < 1e-3f && b.a <= 0.48f) has_smoke_wisp = true;
        if (b.z > 10.45f) at_rucksack_fuse = false;  // fuse tip is behind shoulders (-Z when facing South), never on chest
    }
    check(has_pinprick_spark && has_smoke_wisp && at_rucksack_fuse && v_bomber.additive_billboards.empty() && v_bomber.glows.empty(),
          "Bomber Ant Ctrl+3 emits tiny pinprick orange sparks and faint grey smoke at rucksack fuse tip with zero chest orb");

    const auto v_swimmer = collect_taunt(AntType::Swimmer);
    bool has_aqua_droplets = !v_swimmer.alpha_billboards.empty();
    bool clean_droplets = true;
    for (const auto& b : v_swimmer.alpha_billboards) {
        clean_droplets = clean_droplets && std::fabs(b.kind - 3.0f) < 1e-3f && b.size <= 0.06f && b.a <= 0.65f && b.r < 0.40f && b.b > 0.85f;
    }
    check(has_aqua_droplets && clean_droplets && v_swimmer.additive_billboards.empty() && v_swimmer.alpha_discs.empty() && v_swimmer.glows.empty(),
          "Swimmer Ant Ctrl+3 emits clean small translucent aqua snorkel droplets with zero mask glow");

    for (AntType pure_cls : {AntType::Combat, AntType::Thief, AntType::Worker}) {
        const auto v_pure = collect_taunt(pure_cls);
        check(v_pure.additive_billboards.empty() && v_pure.alpha_billboards.empty() &&
              v_pure.additive_discs.empty() && v_pure.alpha_discs.empty() && v_pure.glows.empty(),
              "class " + std::to_string(static_cast<int>(pure_cls)) + " Ctrl+3 emits zero glowing orbs or light spots");
    }

    // no particles once the emote has played out (elapsed = whole duration)
    scene.ants.clear();
    ants::app::SceneAnt done = quiet;
    done.type = AntType::Fire;
    done.raw_type = AntType::Fire;
    done.emote_kind = 3u;
    done.emote_elapsed_ticks = sim::emote_duration_ticks(EmoteKind::Taunt);
    scene.ants.push_back(done);
    ants::app::render3d::VfxFrameData fin{};
    ants::app::render3d::collect_vfx_frame(scene, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, nullptr, nullptr, fin, false);
    check(fin.alpha_billboards.empty() && fin.additive_billboards.empty(), "no cue once the emote has played out");
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::printf("Running test_emotes_422 (Issue #422)...\n");
    test_wire();
    test_kinds_and_expiry();
    test_cosmetic_and_deterministic();
    test_cancel();
    test_throttle_and_validation();
    test_hud_keys();
    test_pose();
    test_vfx_cue();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
