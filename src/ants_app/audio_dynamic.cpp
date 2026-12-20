#include "ants_app/audio_dynamic.hpp"
#include "audio_mixer_internal.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <tuple>
#include <utility>

namespace ants::app {

namespace {

uint32_t next_xorshift32(uint32_t& state) noexcept {
    uint32_t x = (state != 0u) ? state : 0x9E3779B9u;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = (x != 0u) ? x : 0x6D2B79F5u;
    return state;
}

float next_unit_float(uint32_t& state) noexcept {
    return static_cast<float>(next_xorshift32(state) & 0xFFFFFFu) * (1.0f / 16777215.0f);
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv.size(), '\0');
    for (size_t i = 0u; i < sv.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(sv[i])));
    }
    return out;
}

bool contains_ci(std::string_view haystack, std::string_view needle_lower) {
    if (needle_lower.empty() || haystack.size() < needle_lower.size()) return false;
    const std::string lower = to_lower_ascii(haystack);
    return lower.find(needle_lower) != std::string::npos;
}

struct CueEntry {
    uint32_t id;
    const char* canonical;
    const char* legacy_alias;
};

constexpr CueEntry kCueTable[] = {
    {SoundId::ButtonClick,    "button_click",      "buttonclick"},
    {SoundId::PowerUpHeal,    "powerup_heal",      "powerupc"},
    {SoundId::PowerUpChime,   "powerup_chime",     "powerupc2"},
    {SoundId::CombatNetFairy, "combat_scuffle",    "combatnetfairy"},
    {SoundId::BombDetonate,   "bomb_detonate",     "bombexp"},
    {SoundId::FireBurnout,    "fire_burnout",      "fireburnout"},
    {SoundId::GeneralOrders,  "worker_orders",     "gantorders"},
    {SoundId::GeneralReady,   "worker_ready",      "gantrdy"},
    {SoundId::GeneralCommand, "worker_command",    "gantcommand"},
    {SoundId::GeneralAttack,  "worker_attack",     "gantattack"},
    {SoundId::GeneralGo,      "worker_go",         "gantgo"},
    {SoundId::ThiefReady,     "thief_ready",       "theifrdy"},
    {SoundId::ThiefGo,        "thief_go",          "theifgo"},
    {SoundId::ThiefAttack,    "thief_attack",      "theifattack"},
    {SoundId::ThiefDo,        "thief_do",          "theifdo"},
    {SoundId::FireReady,      "fire_ready",        "firerdy"},
    {SoundId::FireGo,         "fire_go",           "firego"},
    {SoundId::FireAttack,     "fire_attack",       "fireattack"},
    {SoundId::FireDo,         "fire_do",           "firedo"},
    {SoundId::CombatReady2,   "combat_ready2",     "combrdy2"},
    {SoundId::CombatReady1,   "combat_ready1",     "combrdy1"},
    {SoundId::CombatGo1,      "combat_go1",        "combgo1"},
    {SoundId::CombatGo2,      "combat_go2",        "combgo2"},
    {SoundId::CombatDo2,      "combat_do2",        "combdo2"},
    {SoundId::CombatDo1,      "combat_do1",        "combdo1"},
    {SoundId::BridgeReady,    "swimmer_ready",     "brdgrdy"},
    {SoundId::BridgeGo,       "swimmer_go",        "brdggo"},
    {SoundId::BridgeAttack,   "swimmer_attack",    "brdgat"},
    {SoundId::BridgeDo,       "swimmer_do",        "brdgdo"},
    {SoundId::BomberReady,    "bomber_ready",      "bombrdy"},
    {SoundId::BomberGo,       "bomber_go",         "bombgo"},
    {SoundId::BomberAttack,   "bomber_attack",     "bombattack"},
    {SoundId::BomberDo,       "bomber_do",         "bombdo"},
    {SoundId::PlayerDropOut,  "player_dropout",    "playerout"},
    {SoundId::PlayerDefeat,   "player_defeat",     "losers"},
    {SoundId::ExitHill,       "exit_hill",         "exithill"},
    {SoundId::Countdown,      "countdown",         "countdwn"},
    {SoundId::ChatSendA,      "chat_send_a",       "chatsnda"},
    {SoundId::ChatSend,       "chat_send",         "chatsnd"},
    {SoundId::Bump,           "bump",              "footstep"},
    {SoundId::Anthill,        "anthill",           "raid_alarm"},
    {SoundId::AllianceBreak,  "alliance_break",    "allyoff"},
    {SoundId::AllianceOn,     "alliance_on",       "allyon"},
    {SoundId::AlliancePro,    "alliance_propose",  "allypro"},
    {SoundId::AllianceNot,    "alliance_reject",   "allynot"},
    {SoundId::AllianceYes,    "alliance_accept",   "allyyes"},
    {SoundId::ThirtySeconds,  "thirty_seconds",    "30sec"},
    {SoundId::OneMinute,      "one_minute",        "1min"},
    {SoundId::VictoryFanfare, "victory_fanfare",   "winner"},
    {SoundId::MeleeAttack,    "melee_attack",      "attack"},
    {SoundId::BaseAlarmSiren, "base_alarm",        "underattack"},
    {SoundId::CombatAttack1,  "combat_attack1",    "combat1"},
    {SoundId::CombatAttack2,  "combat_attack2",    "combat2"},
    {SoundId::AntStop,        "ant_stop",          "antstop"},
    {SoundId::PowerUpDrop,    "powerup_drop",      "powerdrip"},
    {SoundId::CantGo,         "cant_go",           "cantgo"},
    {SoundId::FlingThumpA,    "fling_thump_a",     "flythumpa"},
    {SoundId::FlingThumpB,    "fling_thump_b",     "flythumpb"},
    {SoundId::FoodHarvest,    "food_harvest",      "harvest"},
    {SoundId::FireBeam,       "fire_beam",         "firestarta"},
    {SoundId::FireErupt,      "fire_erupt",        "firestartb"},
    {SoundId::FireExtinguish, "fire_extinguish",   "fireextinguish"},
    {SoundId::StunRecover,    "stun",              "stun_recover"},
    {SoundId::WaterSplash,    "water_splash",      "splash"},
    {SoundId::AntDrown,       "ant_drown",         "antdrown"},
    {SoundId::BombDefuseGrab, "bomb_defuse_grab",  "bombdrop"},
    {SoundId::BombBodySquash, "bomb_body_squash",  "bombmuffle"},
    {SoundId::AttackAlt,      "attack_alt",        "worker_hit"},
    {SoundId::FoodGrab,       "food_grab",         "foodgrab"},
    {SoundId::HeavyPunch,     "heavy_punch",       "attack2"},
    {SoundId::WaterAttack,    "water_attack",      "waterattack"},
    {SoundId::ShovelGravel,   "shovel_gravel",     "shovelgravel"},
    {SoundId::ShovelWater,    "shovel_water",      "shovelwater"},
    {SoundId::ThiefWhip,      "thief_whip",        "theifwhip"},
    {SoundId::ThiefDive,      "thief_dive",        "steala"},
    {SoundId::ThiefRummage,   "thief_rummage",     "stealb"},
    {SoundId::ThiefEmerge,    "thief_emerge",      "stealc"},
    {SoundId::BaseScoreUp,    "base_score_up",     "scoreup"},
    {SoundId::BaseScoreDn,    "base_score_down",   "scoredn"},
    {SoundId::NavButtonClick, "nav_button_click",  "navbuttonclick"},
    {SoundId::BombPick,       "bomb_pick",         "bombpick"},
    // Steam v1 cues (#430)
    {SoundId::CliffFall,      "cliff_fall",        "clifffall"},
    {SoundId::CliffSplat,     "cliff_splat",       "cliffsplat"},
    {SoundId::PlatformGlide,  "platform_glide",    "platformglide"},
    {SoundId::PlatformDock,   "platform_dock",     "platformdock"},
    {SoundId::VolcanoWarning, "volcano_warning",   "volcanowarning"},
    {SoundId::VolcanoErupt,   "volcano_erupt",     "volcanoerupt"},
    {SoundId::LavaBurn,       "lava_burn",         "lavaburn"},
    {SoundId::EmoteWave,      "emote_wave",        "emotewave"},
    {SoundId::EmoteCheer,     "emote_cheer",       "emotecheer"},
    {SoundId::EmoteTaunt,     "emote_taunt",       "emotetaunt"},
    {SoundId::EmoteDance,     "emote_dance",       "emotedance"},
    {SoundId::VoWorkerEmote1,  "vo_worker_emote1",  ""},
    {SoundId::VoWorkerEmote2,  "vo_worker_emote2",  ""},
    {SoundId::VoWorkerEmote3,  "vo_worker_emote3",  ""},
    {SoundId::VoWorkerEmote4,  "vo_worker_emote4",  ""},
    {SoundId::VoCombatEmote1,  "vo_combat_emote1",  ""},
    {SoundId::VoCombatEmote2,  "vo_combat_emote2",  ""},
    {SoundId::VoCombatEmote3,  "vo_combat_emote3",  ""},
    {SoundId::VoCombatEmote4,  "vo_combat_emote4",  ""},
    {SoundId::VoBomberEmote1,  "vo_bomber_emote1",  ""},
    {SoundId::VoBomberEmote2,  "vo_bomber_emote2",  ""},
    {SoundId::VoBomberEmote3,  "vo_bomber_emote3",  ""},
    {SoundId::VoBomberEmote4,  "vo_bomber_emote4",  ""},
    {SoundId::VoFireEmote1,    "vo_fire_emote1",    ""},
    {SoundId::VoFireEmote2,    "vo_fire_emote2",    ""},
    {SoundId::VoFireEmote3,    "vo_fire_emote3",    ""},
    {SoundId::VoFireEmote4,    "vo_fire_emote4",    ""},
    {SoundId::VoThiefEmote1,   "vo_thief_emote1",   ""},
    {SoundId::VoThiefEmote2,   "vo_thief_emote2",   ""},
    {SoundId::VoThiefEmote3,   "vo_thief_emote3",   ""},
    {SoundId::VoThiefEmote4,   "vo_thief_emote4",   ""},
    {SoundId::VoSwimmerEmote1, "vo_swimmer_emote1", ""},
    {SoundId::VoSwimmerEmote2, "vo_swimmer_emote2", ""},
    {SoundId::VoSwimmerEmote3, "vo_swimmer_emote3", ""},
    {SoundId::VoSwimmerEmote4, "vo_swimmer_emote4", ""},
};

struct RawLoadedVariant {
    uint32_t order{0};
    std::string filename;
    ants::assets::SoundClip clip;
};

bool load_sfx_variants_from_dir(
    const std::filesystem::path& dir,
    std::unordered_map<uint32_t, std::vector<ants::assets::SoundClip>>& out_by_id) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;

    std::unordered_map<uint32_t, std::vector<RawLoadedVariant>> grouped;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string fname = entry.path().filename().string();
        uint32_t id = 0u;
        uint32_t var_order = 0u;
        if (!parse_sfx_wav_filename(fname, id, var_order)) continue;
        ants::assets::SoundClip clip;
        if (!audio_detail::parse_wav_sound_clip(entry.path(), id, clip)) continue;
        grouped[id].push_back(RawLoadedVariant{var_order, fname, std::move(clip)});
    }
    if (grouped.empty()) return false;

    for (auto& kv : grouped) {
        auto& list = kv.second;
        std::sort(list.begin(), list.end(), [](const RawLoadedVariant& a, const RawLoadedVariant& b) {
            return std::tie(a.order, a.filename) < std::tie(b.order, b.filename);
        });
        bool has_v1 = false;
        size_t numbered_count = 0u;
        for (const auto& item : list) {
            if (item.order == 1u) has_v1 = true;
            if (item.order >= 1u) ++numbered_count;
        }
        std::vector<ants::assets::SoundClip> clips;
        clips.reserve(list.size());
        for (auto& item : list) {
            if (item.order == 0u && has_v1 && numbered_count >= 2u) {
                continue;  // Explicit _v1.._vN set supersedes unnumbered base file in same folder
            }
            clips.push_back(std::move(item.clip));
        }
        if (!clips.empty()) {
            out_by_id[kv.first] = std::move(clips);
        }
    }
    return !out_by_id.empty();
}

std::string normalize_root_prefix(const std::string& root) {
    if (root.empty()) return {};
    const char back = root.back();
    if (back == '/' || back == '\\') return root;
    return root + "/";
}

}  // namespace

const char* sound_cue_name(uint32_t sound_id) noexcept {
    for (const auto& entry : kCueTable) {
        if (entry.id == sound_id) return entry.canonical;
    }
    return "";
}

bool lookup_cue_sound_id(std::string_view cue_name, uint32_t& out_sound_id) noexcept {
    if (cue_name.empty()) return false;
    const std::string lower = to_lower_ascii(cue_name);
    for (const auto& entry : kCueTable) {
        if (lower == entry.canonical ||
            (entry.legacy_alias[0] != '\0' && lower == entry.legacy_alias)) {
            out_sound_id = entry.id;
            return true;
        }
    }
    return false;
}

bool parse_sfx_wav_filename(const std::string& filename,
                            uint32_t& out_sound_id,
                            uint32_t& out_variant_order) noexcept {
    if (filename.size() < 5u) return false;
    const std::string lower = to_lower_ascii(filename);
    if (lower.compare(lower.size() - 4u, 4u, ".wav") != 0) return false;

    std::string stem = lower.substr(0u, lower.size() - 4u);
    uint32_t variant_order = 0u;

    // Detect optional trailing "_v<digits>" (e.g. _v1 .. _v16)
    const size_t us_pos = stem.rfind("_v");
    if (us_pos != std::string::npos && us_pos > 0u && us_pos + 2u < stem.size()) {
        bool all_digits = true;
        uint32_t parsed_v = 0u;
        for (size_t i = us_pos + 2u; i < stem.size(); ++i) {
            const char c = stem[i];
            if (c < '0' || c > '9') {
                all_digits = false;
                break;
            }
            parsed_v = parsed_v * 10u + static_cast<uint32_t>(c - '0');
            if (parsed_v > 64u) {
                all_digits = false;
                break;
            }
        }
        if (all_digits && parsed_v >= 1u) {
            variant_order = parsed_v;
            stem.erase(us_pos);
        }
    }

    // 1. Classic / indexed pattern: "sound_NNN" or "sound_NNN_*"
    if (stem.size() >= 7u && stem.compare(0u, 6u, "sound_") == 0) {
        size_t i = 6u;
        uint32_t id = 0u;
        size_t digits = 0u;
        while (i < stem.size() && std::isdigit(static_cast<unsigned char>(stem[i])) != 0) {
            id = id * 10u + static_cast<uint32_t>(stem[i] - '0');
            ++digits;
            ++i;
            if (id > 1024u) return false;
        }
        if (digits > 0u && (i == stem.size() || stem[i] == '_')) {
            out_sound_id = id;
            out_variant_order = variant_order;
            return true;
        }
    }

    // 2. Named cue pattern: "<cue_name>" (with optional _v1.._v4 already stripped)
    uint32_t named_id = 0u;
    if (lookup_cue_sound_id(stem, named_id)) {
        out_sound_id = named_id;
        out_variant_order = variant_order;
        return true;
    }

    return false;
}

SfxVariationProfile default_sfx_variation_profile(uint32_t sound_id) noexcept {
    switch (sound_id) {
        case SoundId::ButtonClick:
        case SoundId::NavButtonClick:
            return SfxVariationProfile{0.96f, 1.04f, 0.95f, 1.02f};

        case SoundId::CombatNetFairy:
        case SoundId::FireBurnout:
        case SoundId::ExitHill:
        case SoundId::Bump:
        case SoundId::MeleeAttack:
        case SoundId::FlingThumpA:
        case SoundId::FlingThumpB:
        case SoundId::FoodHarvest:
        case SoundId::FireBeam:
        case SoundId::FireErupt:
        case SoundId::FireExtinguish:
        case SoundId::StunRecover:
        case SoundId::WaterSplash:
        case SoundId::AntDrown:
        case SoundId::BombDefuseGrab:
        case SoundId::BombBodySquash:
        case SoundId::AttackAlt:
        case SoundId::FoodGrab:
        case SoundId::HeavyPunch:
        case SoundId::WaterAttack:
        case SoundId::ShovelGravel:
        case SoundId::ShovelWater:
        case SoundId::ThiefWhip:
        case SoundId::ThiefDive:
        case SoundId::ThiefRummage:
        case SoundId::ThiefEmerge:
        case SoundId::BombPick:
        case SoundId::CliffFall:
        case SoundId::CliffSplat:
        case SoundId::PlatformGlide:
        case SoundId::PlatformDock:
        case SoundId::VolcanoErupt:
        case SoundId::LavaBurn:
        case SoundId::EmoteWave:
        case SoundId::EmoteCheer:
        case SoundId::EmoteTaunt:
        case SoundId::EmoteDance:
            return SfxVariationProfile{0.94f, 1.06f, 0.94f, 1.04f};

        default:
            return SfxVariationProfile{1.0f, 1.0f, 1.0f, 1.0f};
    }
}

size_t VariantRingBuffer::pick_next(size_t variant_count, uint32_t& rng_state) noexcept {
    if (variant_count <= 1u) {
        last_picked = 0u;
        return 0u;
    }

    const size_t clamped_n = std::min<size_t>(variant_count, 64u);
    const size_t exclude_target = (clamped_n >= 3u) ? 2u : 1u;
    const size_t exclude_count = std::min<size_t>(static_cast<size_t>(count), exclude_target);

    std::array<uint16_t, 64> candidates{};
    size_t candidate_count = 0u;
    for (size_t idx = 0u; idx < clamped_n; ++idx) {
        bool recently_used = false;
        for (size_t back = 0u; back < exclude_count; ++back) {
            const size_t slot = (static_cast<size_t>(write_pos) + kHistoryCapacity - 1u - back) % kHistoryCapacity;
            if (history[slot] == static_cast<uint16_t>(idx)) {
                recently_used = true;
                break;
            }
        }
        if (!recently_used) {
            candidates[candidate_count++] = static_cast<uint16_t>(idx);
        }
    }

    uint16_t chosen = 0u;
    if (candidate_count > 0u) {
        const uint32_t r = next_xorshift32(rng_state);
        chosen = candidates[static_cast<size_t>(r) % candidate_count];
    } else {
        chosen = static_cast<uint16_t>((static_cast<size_t>(last_picked) + 1u) % clamped_n);
    }

    history[write_pos] = chosen;
    write_pos = static_cast<uint8_t>((static_cast<size_t>(write_pos) + 1u) % kHistoryCapacity);
    if (count < static_cast<uint8_t>(kHistoryCapacity)) ++count;
    last_picked = chosen;
    return static_cast<size_t>(chosen);
}

bool is_critical_unattenuated_cue(uint32_t sound_id) noexcept {
    if (sound_id >= 10000u) return true;  // Synthesized tactical pings, tutorial chimes, attack alerts
    switch (sound_id) {
        case SoundId::ButtonClick:
        case SoundId::NavButtonClick:
        case SoundId::Countdown:
        case SoundId::ThirtySeconds:
        case SoundId::OneMinute:
        case SoundId::Anthill:
        case SoundId::BaseAlarmSiren:
        case SoundId::VolcanoWarning:
        case SoundId::BaseScoreUp:
        case SoundId::BaseScoreDn:
        case SoundId::VictoryFanfare:
        case SoundId::PlayerDefeat:
        case SoundId::PlayerDropOut:
        case SoundId::AllianceBreak:
        case SoundId::AllianceOn:
        case SoundId::AlliancePro:
        case SoundId::AllianceNot:
        case SoundId::AllianceYes:
        case SoundId::ChatSendA:
        case SoundId::ChatSend:
            return true;
        default:
            return false;
    }
}

float compute_stereo_pan_3d(float world_x_tiles, float listener_x_tiles, float half_w_tiles) noexcept {
    if (!std::isfinite(world_x_tiles) || !std::isfinite(listener_x_tiles)) return 0.0f;
    const float safe_half_w = (std::isfinite(half_w_tiles) && half_w_tiles > 0.0f) ? half_w_tiles : 12.0f;
    const float pan_span = std::max(safe_half_w * 1.15f, 3.5f);
    const float u = std::clamp((world_x_tiles - listener_x_tiles) / pan_span, -1.0f, 1.0f);
    // C1 smooth cubic curve: slope 1.5 at center, soft 0-derivative shoulder at |u| == 1
    const float shaped = u * (1.5f - 0.5f * u * u);
    return std::clamp(shaped * kMaxStereoPan3D, -kMaxStereoPan3D, kMaxStereoPan3D);
}

void equal_power_pan_gains(float pan, float& out_left, float& out_right) noexcept {
    const float clamped = std::isfinite(pan) ? std::clamp(pan, -kMaxStereoPan3D, kMaxStereoPan3D) : 0.0f;
    constexpr float kQuarterPi = 0.7853981633974483f;
    const float theta = (clamped + 1.0f) * kQuarterPi;
    out_left = std::cos(theta);
    out_right = std::sin(theta);
}

float compute_zoom_attenuation_3d(float zoom) noexcept {
    const float z = (std::isfinite(zoom) && zoom > 0.0f)
                        ? std::clamp(zoom, kMinCameraZoom3D, kMaxCameraZoom3D)
                        : 1.0f;
    if (z >= 1.0f) {
        // Intimate, crisp close-up presence scaling smoothly up to 16x macro zoom (log2(16) == 4 -> 1.24)
        return 1.0f + 0.06f * std::log2(z);
    }
    // Gentle wide-overview attenuation so tactical zoom-outs never sound cluttered or overwhelming
    const float octaves_out = std::clamp(-std::log2(z), 0.0f, 4.321928f);
    return 1.0f / (1.0f + 0.34f * octaves_out);
}

float compute_distance_attenuation_3d(float dx_tiles, float dz_tiles, float zoom) noexcept {
    if (!std::isfinite(dx_tiles) || !std::isfinite(dz_tiles)) return 0.0f;
    const float z = (std::isfinite(zoom) && zoom > 0.0f)
                        ? std::clamp(zoom, kMinCameraZoom3D, kMaxCameraZoom3D)
                        : 1.0f;
    const float dist = std::hypot(dx_tiles, dz_tiles);
    const float ref_radius = std::clamp(18.0f / std::sqrt(std::clamp(z, 0.20f, 9.0f)), 6.0f, 40.0f);
    const float norm = dist / ref_radius;
    float atten = 1.0f / (1.0f + norm * std::sqrt(norm));
    if (dist > 96.0f) {
        const float horizon = 1.0f - std::clamp((dist - 96.0f) / 48.0f, 0.0f, 1.0f);
        atten *= horizon;
    }
    return atten;
}

void compute_spatial_3d_gains(const Listener3DState& listener,
                              float world_x_tiles,
                              float world_z_tiles,
                              uint32_t sound_id,
                              float base_gain,
                              float& out_left,
                              float& out_right,
                              float* out_pan) noexcept {
    const float safe_base = std::isfinite(base_gain) ? std::max(0.0f, base_gain) : 0.0f;
    if (is_critical_unattenuated_cue(sound_id)) {
        // Critical alerts / UI / countdowns remain centered (or lightly directional for world sirens)
        // at full clarity without wide-zoom or off-screen muffling.
        float pan = 0.0f;
        if (sound_id == SoundId::BaseAlarmSiren || sound_id == SoundId::VolcanoWarning) {
            pan = 0.35f * compute_stereo_pan_3d(world_x_tiles, listener.center_x_tiles, listener.half_w_tiles);
        }
        float pl = 0.0f;
        float pr = 0.0f;
        equal_power_pan_gains(pan, pl, pr);
        // Normalize center equal-power (-3 dB) by sqrt(2) so critical cues maintain full 1.0 clarity
        constexpr float kSqrt2 = 1.41421356f;
        out_left = safe_base * pl * kSqrt2;
        out_right = safe_base * pr * kSqrt2;
        if (out_pan) *out_pan = pan;
        return;
    }

    const float pan = compute_stereo_pan_3d(world_x_tiles, listener.center_x_tiles, listener.half_w_tiles);
    float pan_l = 0.0f;
    float pan_r = 0.0f;
    equal_power_pan_gains(pan, pan_l, pan_r);

    const float dx = world_x_tiles - listener.center_x_tiles;
    const float dz = world_z_tiles - listener.center_z_tiles;
    const float zoom_gain = compute_zoom_attenuation_3d(listener.zoom);
    const float dist_gain = compute_distance_attenuation_3d(dx, dz, listener.zoom);
    const float total = safe_base * zoom_gain * dist_gain;
    out_left = total * pan_l;
    out_right = total * pan_r;
    if (out_pan) *out_pan = pan;
}

AudioBiome detect_map_biome(const ants::assets::LevelData& level,
                            bool grid_is_canyon,
                            const std::string& map_path) noexcept {
    const std::string fname = map_path.empty()
                                  ? std::string()
                                  : std::filesystem::u8path(map_path).filename().u8string();
    // Check Volcano before grid_is_canyon because VOLCANO.LVL (#418) shares the canyon flying-deck flag.
    if (contains_ci(level.description, "volcano") || contains_ci(level.description, "magma") ||
        contains_ci(level.description, "caldera") || contains_ci(level.description, "lava") ||
        contains_ci(fname, "volcano") || contains_ci(fname, "magma") ||
        contains_ci(fname, "caldera") || contains_ci(fname, "lava")) {
        return AudioBiome::Volcano;
    }
    if (grid_is_canyon) return AudioBiome::GrandCanyon;
    if (contains_ci(level.description, "canyon") || contains_ci(level.description, "gorge") ||
        contains_ci(level.description, "mesa") || contains_ci(fname, "canyon") ||
        contains_ci(fname, "gorge") || contains_ci(fname, "mesa")) {
        return AudioBiome::GrandCanyon;
    }
    return AudioBiome::Backyard;
}

MusicRoute music_route_for_biome(AudioBiome biome) noexcept {
    switch (biome) {
        case AudioBiome::GrandCanyon: return MusicRoute::GrandCanyon;
        case AudioBiome::Volcano:     return MusicRoute::Volcano;
        case AudioBiome::Backyard:    return MusicRoute::Backyard;
        case AudioBiome::None:        return MusicRoute::Menu;
    }
    return MusicRoute::Backyard;
}

bool is_combat_escalation_cue(uint32_t sound_id, float& out_impulse) noexcept {
    switch (sound_id) {
        case SoundId::BombDetonate:
        case SoundId::BaseAlarmSiren:
        case SoundId::VolcanoErupt:
            out_impulse = 0.65f;
            return true;
        case SoundId::FireErupt:
        case SoundId::FireBeam:
        case SoundId::HeavyPunch:
        case SoundId::CombatNetFairy:
        case SoundId::LavaBurn:
            out_impulse = 0.35f;
            return true;
        case SoundId::MeleeAttack:
        case SoundId::AttackAlt:
        case SoundId::WaterAttack:
        case SoundId::ThiefWhip:
        case SoundId::ThiefEmerge:
            out_impulse = 0.24f;
            return true;
        default:
            out_impulse = 0.0f;
            return false;
    }
}

// ================================================================================================
// AudioMixer Dynamic Systems Implementation
// ================================================================================================

void AudioMixer::set_audio_data_root(const std::string& data_root) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    audio_data_root_ = normalize_root_prefix(data_root);
}

std::string AudioMixer::audio_data_root() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return audio_data_root_;
}

bool AudioMixer::init_with_overlay(const std::string& primary_v1_sfx_dir,
                                   const std::string& fallback_sfx_dir,
                                   uint32_t output_sample_rate) {
    namespace fs = std::filesystem;
    std::unordered_map<uint32_t, std::vector<ants::assets::SoundClip>> v1_map;
    std::unordered_map<uint32_t, std::vector<ants::assets::SoundClip>> fb_map;

    const bool has_v1 = !primary_v1_sfx_dir.empty() &&
                        load_sfx_variants_from_dir(fs::u8path(primary_v1_sfx_dir), v1_map);
    const bool has_fb = !fallback_sfx_dir.empty() &&
                        load_sfx_variants_from_dir(fs::u8path(fallback_sfx_dir), fb_map);
    if (!has_v1 && !has_fb) return false;

    uint32_t max_id = 0u;
    for (const auto& kv : fb_map) max_id = std::max(max_id, kv.first);
    for (const auto& kv : v1_map) max_id = std::max(max_id, kv.first);

    std::vector<std::vector<ants::assets::SoundClip>> merged_variants(static_cast<size_t>(max_id) + 1u);
    std::vector<ants::assets::SoundClip> primary_clips(static_cast<size_t>(max_id) + 1u);

    for (uint32_t id = 0u; id <= max_id; ++id) {
        const auto it_v1 = v1_map.find(id);
        const auto it_fb = fb_map.find(id);
        if (it_v1 != v1_map.end() && !it_v1->second.empty()) {
            merged_variants[id] = std::move(it_v1->second);
            primary_clips[id] = merged_variants[id].front();
        } else if (it_fb != fb_map.end() && !it_fb->second.empty()) {
            merged_variants[id] = std::move(it_fb->second);
            primary_clips[id] = merged_variants[id].front();
        }
    }

    std::lock_guard<std::mutex> lock(mixer_mutex_);
    for (auto& ch : channels_) {
        ch.active = false;
        ch.clip = nullptr;
    }
    owned_clips_ = std::move(primary_clips);
    variant_clips_ = std::move(merged_variants);
    variant_rings_.clear();
    variation_rng_ = 0x9E3779B9u;
    archive_ = nullptr;
    output_sample_rate_ = output_sample_rate;
    limiter_env_ = 0.0f;
    sample_clock_ = 0u;
    cant_go_last_sample_by_owner_.clear();
    storm_ = StormSynthState{};
    storm_.weather_gain_now =
        (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    return true;
}

void AudioMixer::register_sound_variants(uint32_t sound_id,
                                         std::vector<ants::assets::SoundClip> variants) {
    if (sound_id > 1024u) return;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    for (auto& ch : channels_) {
        if (ch.active && ch.sound_id == sound_id) {
            ch.active = false;
            ch.clip = nullptr;
        }
    }
    if (sound_id >= variant_clips_.size()) {
        variant_clips_.resize(static_cast<size_t>(sound_id) + 1u);
    }
    if (sound_id >= owned_clips_.size()) {
        owned_clips_.resize(static_cast<size_t>(sound_id) + 1u);
    }
    variant_clips_[sound_id] = std::move(variants);
    if (!variant_clips_[sound_id].empty()) {
        owned_clips_[sound_id] = variant_clips_[sound_id].front();
    } else {
        owned_clips_[sound_id] = ants::assets::SoundClip{};
    }
    variant_rings_[sound_id].reset();
}

size_t AudioMixer::sound_variant_count(uint32_t sound_id) const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (sound_id < variant_clips_.size() && !variant_clips_[sound_id].empty()) {
        return variant_clips_[sound_id].size();
    }
    const ants::assets::SoundClip* single = lookup_clip(sound_id);
    return single ? 1u : 0u;
}

size_t AudioMixer::last_variant_played(uint32_t sound_id) const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const auto it = variant_rings_.find(sound_id);
    return (it != variant_rings_.end()) ? static_cast<size_t>(it->second.last_picked) : 0u;
}

void AudioMixer::set_sfx_randomization_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    sfx_randomization_enabled_ = enabled;
}

bool AudioMixer::sfx_randomization_enabled() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return sfx_randomization_enabled_;
}

void AudioMixer::set_sfx_variation_profile(uint32_t sound_id, const SfxVariationProfile& profile) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    SfxVariationProfile sanitized{};
    sanitized.pitch_min = std::clamp(std::min(profile.pitch_min, profile.pitch_max), 0.50f, 2.00f);
    sanitized.pitch_max = std::clamp(std::max(profile.pitch_min, profile.pitch_max), 0.50f, 2.00f);
    sanitized.gain_min = std::clamp(std::min(profile.gain_min, profile.gain_max), 0.10f, 1.50f);
    sanitized.gain_max = std::clamp(std::max(profile.gain_min, profile.gain_max), 0.10f, 1.50f);
    custom_variation_profiles_[sound_id] = sanitized;
}

SfxVariationProfile AudioMixer::variation_profile_locked(uint32_t sound_id) const noexcept {
    const auto it = custom_variation_profiles_.find(sound_id);
    if (it != custom_variation_profiles_.end()) return it->second;
    return default_sfx_variation_profile(sound_id);
}

SfxVariationProfile AudioMixer::sfx_variation_profile(uint32_t sound_id) const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return variation_profile_locked(sound_id);
}

const ants::assets::SoundClip* AudioMixer::select_clip_and_variation_locked(
    uint32_t sound_id,
    float& out_pitch,
    float& out_gain_jitter) {
    out_pitch = 1.0f;
    out_gain_jitter = 1.0f;

    const ants::assets::SoundClip* chosen = nullptr;
    if (sound_id < variant_clips_.size() && !variant_clips_[sound_id].empty()) {
        const auto& pool = variant_clips_[sound_id];
        const size_t idx = variant_rings_[sound_id].pick_next(pool.size(), variation_rng_);
        chosen = &pool[idx];
        if (chosen->pcm_data.empty()) chosen = nullptr;
    } else {
        chosen = lookup_clip(sound_id);
    }
    if (!chosen) return nullptr;

    if (sfx_randomization_enabled_) {
        const SfxVariationProfile prof = variation_profile_locked(sound_id);
        if (prof.has_variation()) {
            const float rp = next_unit_float(variation_rng_);
            const float rg = next_unit_float(variation_rng_);
            out_pitch = prof.pitch_min + (prof.pitch_max - prof.pitch_min) * rp;
            out_gain_jitter = prof.gain_min + (prof.gain_max - prof.gain_min) * rg;
        }
    }
    return chosen;
}

float AudioMixer::channel_pitch_scale(int channel_id) const {
    if (channel_id < 0 || channel_id >= static_cast<int>(AUDIO_MIXER_MAX_CHANNELS)) return 1.0f;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const MixerChannel& ch = channels_[static_cast<size_t>(channel_id)];
    return ch.active ? ch.pitch_scale : 1.0f;
}

float AudioMixer::channel_gain_jitter(int channel_id) const {
    if (channel_id < 0 || channel_id >= static_cast<int>(AUDIO_MIXER_MAX_CHANNELS)) return 1.0f;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const MixerChannel& ch = channels_[static_cast<size_t>(channel_id)];
    return ch.active ? ch.gain_jitter : 1.0f;
}

void AudioMixer::apply_law_3d(MixerChannel& ch, bool snap) const {
    const float sv_gain = gain_from_centibels(attenuation_centibels(sound_volume_, 100));
    float gl = 0.0f;
    float gr = 0.0f;
    compute_spatial_3d_gains(listener_3d_,
                             ch.world_x_tiles,
                             ch.world_z_tiles,
                             ch.sound_id,
                             sv_gain * ch.event_gain,
                             gl,
                             gr,
                             nullptr);
    ch.vol_left = gl;
    ch.vol_right = gr;
    if (snap) {
        ch.mix_left = ch.vol_left;
        ch.mix_right = ch.vol_right;
    }
}

int AudioMixer::play_sfx_at(uint32_t sound_id,
                            float world_x_tiles,
                            float world_z_tiles,
                            float volume,
                            uint8_t priority,
                            bool loop,
                            uint32_t owner) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (sound_volume_ <= 0) return -1;

    float pitch = 1.0f;
    float gain_jitter = 1.0f;
    const ants::assets::SoundClip* clip_ptr = select_clip_and_variation_locked(sound_id, pitch, gain_jitter);
    if (!clip_ptr) return -1;

    const int ch_idx = allocate_channel(priority);
    if (ch_idx < 0) return -1;

    MixerChannel& ch = channels_[static_cast<size_t>(ch_idx)];
    ch.active = true;
    ch.clip = clip_ptr;
    ch.cursor = 0.0;
    ch.pitch_scale = pitch;
    ch.gain_jitter = gain_jitter;
    ch.rate_step = (static_cast<double>(clip_ptr->format.samples_per_sec) /
                    static_cast<double>(output_sample_rate_)) *
                   static_cast<double>(pitch);
    ch.event_gain = std::clamp(volume, 0.0f, 1.5f) * gain_jitter;
    ch.sound_id = sound_id;
    ch.owner = owner;
    ch.priority = priority;
    ch.loop = loop;
    ch.spatial = true;
    ch.spatial_3d = true;
    ch.world_x_tiles = std::isfinite(world_x_tiles) ? world_x_tiles : 0.0f;
    ch.world_z_tiles = std::isfinite(world_z_tiles) ? world_z_tiles : 0.0f;
    ch.world_x = static_cast<int32_t>(std::lround(ch.world_x_tiles * 32.0f));
    ch.world_y = static_cast<int32_t>(std::lround(ch.world_z_tiles * 32.0f));
    if (start_log_) start_log_->push_back({sound_id, owner, ch.world_x, ch.world_y, true, priority});
    apply_law_3d(ch, true);
    return ch_idx;
}

void AudioMixer::set_listener_3d(float center_x_tiles,
                                 float center_z_tiles,
                                 float zoom,
                                 float half_w_tiles,
                                 float half_h_tiles) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const float cx = std::isfinite(center_x_tiles) ? center_x_tiles : 0.0f;
    const float cz = std::isfinite(center_z_tiles) ? center_z_tiles : 0.0f;
    const float z = (std::isfinite(zoom) && zoom > 0.0f)
                        ? std::clamp(zoom, kMinCameraZoom3D, kMaxCameraZoom3D)
                        : 1.0f;
    const float hw = (std::isfinite(half_w_tiles) && half_w_tiles > 0.0f) ? half_w_tiles : 12.0f;
    const float hh = (std::isfinite(half_h_tiles) && half_h_tiles > 0.0f) ? half_h_tiles : 8.0f;

    const bool changed = (std::fabs(cx - listener_3d_.center_x_tiles) > 1e-4f) ||
                         (std::fabs(cz - listener_3d_.center_z_tiles) > 1e-4f) ||
                         (std::fabs(z - listener_3d_.zoom) > 1e-4f) ||
                         (std::fabs(hw - listener_3d_.half_w_tiles) > 1e-4f) ||
                         (std::fabs(hh - listener_3d_.half_h_tiles) > 1e-4f);
    listener_3d_.center_x_tiles = cx;
    listener_3d_.center_z_tiles = cz;
    listener_3d_.zoom = z;
    listener_3d_.half_w_tiles = hw;
    listener_3d_.half_h_tiles = hh;
    if (changed) {
        for (auto& ch : channels_) {
            if (ch.active && ch.spatial_3d) apply_law_3d(ch, false);
        }
    }
}

void AudioMixer::update_listener_3d(const render3d::Camera3D& cam) {
    set_listener_3d(static_cast<float>(cam.center_x_tiles),
                    static_cast<float>(cam.center_z_tiles),
                    cam.zoom,
                    static_cast<float>(cam.half_w_tiles),
                    static_cast<float>(cam.half_h_tiles));
}

Listener3DState AudioMixer::listener_3d() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return listener_3d_;
}

void AudioMixer::set_spatial_3d_simulation(bool enabled) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    spatial_3d_simulation_ = enabled;
}

bool AudioMixer::spatial_3d_simulation() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return spatial_3d_simulation_;
}

void AudioMixer::calculate_spatial_pan_3d(float world_x_tiles,
                                          float world_z_tiles,
                                          uint32_t sound_id,
                                          float base_vol,
                                          float& out_vol_l,
                                          float& out_vol_r,
                                          float* out_pan) const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const float sv_gain = gain_from_centibels(attenuation_centibels(sound_volume_, 100));
    compute_spatial_3d_gains(listener_3d_,
                             world_x_tiles,
                             world_z_tiles,
                             sound_id,
                             sv_gain * base_vol,
                             out_vol_l,
                             out_vol_r,
                             out_pan);
}

// ================================================================================================
// Overlay File Discovery, Biome Ambient Bus & Adaptive Music Routing
// ================================================================================================

std::string AudioMixer::resolve_overlay_file(const std::string& subdir,
                                             const std::vector<std::string>& stem_names,
                                             const std::string& data_root_copy) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    static constexpr std::array<const char*, 4> kExts = {{".wav", ".WAV", ".mp3", ".MP3"}};
    const std::array<std::string, 6> prefixes = {{
        data_root_copy + "assets/audio_v1/" + subdir + "/",
        std::string("assets/audio_v1/") + subdir + "/",
        std::string("../assets/audio_v1/") + subdir + "/",
        data_root_copy + "assets/audio/" + subdir + "/",
        std::string("assets/audio/") + subdir + "/",
        std::string("../assets/audio/") + subdir + "/",
    }};

    for (const std::string& prefix : prefixes) {
        for (const std::string& stem : stem_names) {
            for (const char* ext : kExts) {
                const std::string candidate = prefix + stem + ext;
                if (fs::is_regular_file(fs::u8path(candidate), ec)) {
                    return candidate;
                }
            }
        }
    }
    return {};
}

bool AudioMixer::set_biome_ambience(AudioBiome biome, float crossfade_sec) {
    const uint8_t raw = static_cast<uint8_t>(biome);
    const AudioBiome sanitized =
        (raw <= static_cast<uint8_t>(AudioBiome::Volcano)) ? biome : AudioBiome::None;

    std::string root_copy;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (biome_ambient_ && biome_ambient_->target_biome == sanitized) {
            return biome_ambient_->current != nullptr && biome_ambient_->current->active;
        }
        root_copy = audio_data_root_;
    }

    std::string resolved;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    if (sanitized != AudioBiome::None) {
        std::vector<std::string> stems;
        switch (sanitized) {
            case AudioBiome::Backyard:
                stems = {"amb_backyard", "ambience_backyard", "backyard_ambience", "backyard"};
                break;
            case AudioBiome::GrandCanyon:
                stems = {"amb_grand_canyon", "ambience_grand_canyon", "grand_canyon_ambience", "ambience_canyon", "grand_canyon"};
                break;
            case AudioBiome::Volcano:
                stems = {"amb_volcano", "ambience_volcano", "volcano_ambience", "volcano"};
                break;
            case AudioBiome::None:
                break;
        }
        resolved = resolve_overlay_file("ambience", stems, root_copy);
        if (!resolved.empty()) {
            bytes = load_music_bytes(resolved, nullptr);
        }
    }

    std::unique_ptr<AmbientDeck> incoming;
    if (bytes && !bytes->empty()) {
        auto deck = std::make_unique<AmbientDeck>();
        if (deck->source.open_memory(std::move(bytes))) {
            deck->biome = sanitized;
            deck->filepath = resolved;
            deck->gain_now = (crossfade_sec <= 0.001f) ? 1.0f : 0.0f;
            deck->gain_target = 1.0f;
            deck->fade_rate_per_sec = (crossfade_sec <= 0.001f) ? 1000.0f : (1.0f / crossfade_sec);
            deck->active = true;
            incoming = std::move(deck);
        }
    }

    std::unique_ptr<AmbientDeck> discarded;
    bool active_now = false;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (!biome_ambient_) biome_ambient_ = std::make_unique<BiomeAmbientState>();
        if (sanitized != AudioBiome::None && incoming && !any_ambience_active_locked()) {
            storm_.weather_gain_now =
                (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
        }
        biome_ambient_->target_biome = sanitized;
        discarded = std::move(biome_ambient_->outgoing);
        if (biome_ambient_->current && biome_ambient_->current->active) {
            if (crossfade_sec <= 0.001f) {
                biome_ambient_->current->active = false;
                discarded = std::move(biome_ambient_->current);
            } else {
                biome_ambient_->current->gain_target = 0.0f;
                biome_ambient_->current->fade_rate_per_sec = 1.0f / crossfade_sec;
                biome_ambient_->outgoing = std::move(biome_ambient_->current);
            }
        }
        biome_ambient_->current = std::move(incoming);
        active_now = (biome_ambient_->current != nullptr && biome_ambient_->current->active);
    }
    return active_now;
}

AudioBiome AudioMixer::biome_ambience() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return biome_ambient_ ? biome_ambient_->target_biome : AudioBiome::None;
}

bool AudioMixer::is_biome_ambience_file_active() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return biome_ambient_ && biome_ambient_->current && biome_ambient_->current->active;
}

std::string AudioMixer::biome_ambience_filepath() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return (biome_ambient_ && biome_ambient_->current && biome_ambient_->current->active)
               ? biome_ambient_->current->filepath
               : std::string();
}

std::shared_ptr<const std::vector<uint8_t>> AudioMixer::load_companion_intensity_bytes(
    const std::string& resolved_base_path,
    std::string* out_stem_path) {
    if (resolved_base_path.empty()) return nullptr;
    namespace fs = std::filesystem;
    const fs::path p = fs::u8path(resolved_base_path);
    const std::string stem = p.stem().u8string();
    const std::string lower_stem = to_lower_ascii(stem);
    if (lower_stem.size() >= 8u && lower_stem.compare(lower_stem.size() - 8u, 8u, "_intense") == 0) {
        return nullptr;
    }
    const fs::path dir = p.parent_path();
    std::error_code ec;
    static constexpr std::array<const char*, 4> kExts = {{".wav", ".WAV", ".mp3", ".MP3"}};
    for (const char* ext : kExts) {
        const fs::path cand = dir / fs::u8path(stem + "_intense" + ext);
        if (fs::is_regular_file(cand, ec)) {
            const std::string cand_str = cand.u8string();
            auto bytes = load_music_bytes(cand_str, nullptr);
            if (bytes && !bytes->empty()) {
                if (out_stem_path) *out_stem_path = cand_str;
                return bytes;
            }
        }
    }
    // Also support shared `final_minute_intense.{wav,mp3}` stem for gameplay biome tracks (#431)
    const bool is_non_gameplay =
        contains_ci(lower_stem, "menu") || contains_ci(lower_stem, "intro") ||
        contains_ci(lower_stem, "victory") || contains_ci(lower_stem, "defeat");
    if (!is_non_gameplay) {
        for (const char* ext : kExts) {
            const fs::path cand = dir / fs::u8path(std::string("final_minute_intense") + ext);
            if (fs::is_regular_file(cand, ec)) {
                const std::string cand_str = cand.u8string();
                auto bytes = load_music_bytes(cand_str, nullptr);
                if (bytes && !bytes->empty()) {
                    if (out_stem_path) *out_stem_path = cand_str;
                    return bytes;
                }
            }
        }
    }
    return nullptr;
}

namespace {

std::vector<std::string> route_primary_stems(MusicRoute route) {
    switch (route) {
        case MusicRoute::Menu:
            return {"menu_theme", "menu", "INTRO"};
        case MusicRoute::Backyard:
            return {"backyard_theme", "backyard_chill", "backyard_1", "backyard_2", "backyard_3", "backyard"};
        case MusicRoute::GrandCanyon:
            return {"grand_canyon_theme", "grand_canyon_1", "grand_canyon_2", "grand_canyon", "canyon"};
        case MusicRoute::Volcano:
            return {"volcano_theme", "volcano_1", "volcano_2", "volcano"};
        case MusicRoute::Victory:
            return {"victory_fanfare", "victory"};
        case MusicRoute::Defeat:
            return {"defeat_stinger", "defeat"};
    }
    return {};
}

}  // namespace

bool AudioMixer::has_music_route_track(MusicRoute route) const {
    std::string root_copy;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        root_copy = audio_data_root_;
    }
    if (route == MusicRoute::Victory || route == MusicRoute::Defeat) {
        return !resolve_overlay_file("music", route_primary_stems(route), root_copy).empty();
    }
    const std::string resolved = resolve_music_route_track(route, nullptr);
    if (resolved.empty()) return false;
    return std::filesystem::is_regular_file(std::filesystem::u8path(resolved));
}

std::string AudioMixer::resolve_music_route_track(MusicRoute route, int* inout_last_index) const {
    std::string root_copy;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        root_copy = audio_data_root_;
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    static constexpr std::array<const char*, 4> kExts = {{".wav", ".WAV", ".mp3", ".MP3"}};
    const std::array<std::string, 4> v1_and_custom_dirs = {{
        root_copy + "assets/audio_v1/music/",
        std::string("assets/audio_v1/music/"),
        root_copy + "assets/audio/music/",
        std::string("assets/audio/music/"),
    }};

    const std::vector<std::string> stems = route_primary_stems(route);
    std::vector<std::string> found;
    for (const std::string& dir : v1_and_custom_dirs) {
        for (const std::string& stem : stems) {
            for (const char* ext : kExts) {
                const std::string candidate = dir + stem + ext;
                if (fs::is_regular_file(fs::u8path(candidate), ec)) {
                    found.push_back(candidate);
                    break;
                }
            }
        }
        if (!found.empty()) break;  // First tier (audio_v1 before audio) that has route tracks wins
    }

    if (!found.empty()) {
        if (found.size() == 1u) return found.front();
        int prev = inout_last_index ? *inout_last_index : -1;
        int idx = static_cast<int>(sample_clock() % found.size());
        if (idx == prev) idx = (idx + 1) % static_cast<int>(found.size());
        if (inout_last_index) *inout_last_index = idx;
        return found[static_cast<size_t>(idx)];
    }

    // Classic fallback when dedicated Steam v1 biome/menu track is not yet present on disk
    if (route == MusicRoute::Menu) {
        return root_copy + "assets/audio/music/INTRO.mp3";
    }
    if (route == MusicRoute::Backyard ||
        route == MusicRoute::GrandCanyon ||
        route == MusicRoute::Volcano) {
        static constexpr std::array<const char*, 3> kClassicInGame = {{"ANTS2A", "ANTS2B", "ANTSFUN3"}};
        int prev = inout_last_index ? *inout_last_index : -1;
        int idx = (prev < 0) ? 0 : ((prev + 1) % 3);
        if (inout_last_index) *inout_last_index = idx;
        const std::string v1_try = resolve_overlay_file("music", {kClassicInGame[static_cast<size_t>(idx)]}, root_copy);
        if (!v1_try.empty()) return v1_try;
        return root_copy + "assets/audio/music/" + kClassicInGame[static_cast<size_t>(idx)] + ".mp3";
    }
    return {};  // Victory / Defeat gracefully no-op when absent
}

bool AudioMixer::crossfade_music(const std::string& filepath, bool loop, float crossfade_sec) {
    if (filepath.empty()) return false;
    if (crossfade_sec <= 0.001f) {
        return play_music(filepath, loop);
    }

    std::string resolved = filepath;
    std::shared_ptr<const std::vector<uint8_t>> bytes = load_music_bytes(filepath, &resolved);
    if (!bytes) {
        if (headless_mode_) {
            return play_music(filepath, loop);
        }
        return false;
    }

    std::string stem_path;
    std::shared_ptr<const std::vector<uint8_t>> stem_bytes = load_companion_intensity_bytes(resolved, &stem_path);

    auto next = std::make_unique<MusicStream>();
    if (!next->base.open_memory(std::move(bytes))) {
        std::cerr << "[AudioMixer] Failed to decode music stream: " << resolved << "\n";
        return false;
    }
    if (stem_bytes && next->intense.open_memory(std::move(stem_bytes))) {
        next->has_intense_stem = true;
        next->intense_filepath = stem_path;
    }
    next->is_open = true;
    next->is_playing = true;
    next->is_paused = false;
    next->loop = loop;
    next->filepath = filepath;
    next->resolved_filepath = resolved;

    std::unique_ptr<MusicStream> discarded;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (music_stream_) {
            next->volume = music_stream_->volume;
        }
        discarded = std::move(outgoing_music_stream_);
        if (music_stream_ && music_stream_->is_playing && !music_stream_->is_paused) {
            music_stream_->begin_fade(0.0f, crossfade_sec, true);
            outgoing_music_stream_ = std::move(music_stream_);
            next->fade_volume = 0.0f;
            next->begin_fade(1.0f, crossfade_sec, false);
        } else {
            discarded = std::move(music_stream_);
            next->fade_volume = 1.0f;
        }
        music_stream_ = std::move(next);
    }
    return true;
}

bool AudioMixer::play_music_route(MusicRoute route, float crossfade_sec) {
    int last_idx = -1;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        last_idx = music_director_.last_route_track_idx;
    }
    const std::string track = resolve_music_route_track(route, &last_idx);
    if (track.empty()) {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        music_director_.current_route = route;
        return false;
    }
    const bool should_loop = (route != MusicRoute::Victory && route != MusicRoute::Defeat);
    const bool ok = crossfade_music(track, should_loop, crossfade_sec);
    if (ok) {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        music_director_.current_route = route;
        music_director_.last_route_track_idx = last_idx;
        if (route == MusicRoute::Menu || route == MusicRoute::Victory || route == MusicRoute::Defeat) {
            music_director_.intensity_state = MusicIntensity::Calm;
            music_director_.combat_heat = 0.0f;
            music_director_.final_minute_latched = false;
            music_director_.intensity_target = 0.0f;
        }
    }
    return ok;
}

MusicRoute AudioMixer::current_music_route() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_director_.current_route;
}

bool AudioMixer::has_active_intensity_stem() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_stream_ && music_stream_->is_playing && music_stream_->has_intense_stem;
}

void AudioMixer::notify_combat_intensity(float impulse) {
    if (!std::isfinite(impulse) || impulse <= 0.0f) return;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    music_director_.combat_heat = std::clamp(music_director_.combat_heat + impulse, 0.0f, 3.0f);
    if (!music_director_.final_minute_latched && music_director_.combat_heat >= 1.0f) {
        music_director_.intensity_state = MusicIntensity::Combat;
        music_director_.intensity_target =
            std::clamp(0.75f + 0.25f * ((music_director_.combat_heat - 1.0f) * 0.5f), 0.75f, 1.0f);
    }
}

void AudioMixer::update_match_music_state(uint32_t match_time_remaining_ms,
                                          bool timed_match,
                                          bool match_active,
                                          float dt) {
    const float safe_dt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (!match_active) {
        music_director_.combat_heat = 0.0f;
        music_director_.final_minute_latched = false;
        music_director_.intensity_state = MusicIntensity::Calm;
        music_director_.intensity_target = 0.0f;
    } else {
        if (timed_match && match_time_remaining_ms > 0u &&
            match_time_remaining_ms <= kFinalMinuteMusicThresholdMs) {
            music_director_.final_minute_latched = true;
        }
        if (safe_dt > 0.0f && music_director_.combat_heat > 0.0f) {
            // Smooth ~6.5 s decay of combat heat once skirmishes quiet down
            music_director_.combat_heat = std::max(0.0f, music_director_.combat_heat - safe_dt * 0.22f);
        }
        if (music_director_.final_minute_latched) {
            music_director_.intensity_state = MusicIntensity::FinalMinute;
            music_director_.intensity_target = 1.0f;
        } else if (music_director_.combat_heat >= 1.0f) {
            music_director_.intensity_state = MusicIntensity::Combat;
            music_director_.intensity_target =
                std::clamp(0.75f + 0.25f * ((music_director_.combat_heat - 1.0f) * 0.5f), 0.75f, 1.0f);
        } else if (music_director_.intensity_state == MusicIntensity::Combat &&
                   music_director_.combat_heat >= 0.35f) {
            // Hysteresis band [0.35, 1.0) prevents nervous rapid toggling mid-battle
            music_director_.intensity_target = 0.75f;
        } else {
            music_director_.intensity_state = MusicIntensity::Calm;
            music_director_.intensity_target = 0.0f;
        }
    }

    if (safe_dt > 0.0f) {
        const float tau = (music_director_.intensity_target > music_director_.intensity_now)
                              ? std::max(0.01f, music_director_.attack_sec)
                              : std::max(0.01f, music_director_.release_sec);
        const float max_delta = safe_dt / tau;
        music_director_.intensity_now +=
            std::clamp(music_director_.intensity_target - music_director_.intensity_now,
                       -max_delta,
                       max_delta);
    }
}

void AudioMixer::set_music_intensity_slew(float attack_sec, float release_sec) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    music_director_.attack_sec = std::clamp(attack_sec, 0.005f, 20.0f);
    music_director_.release_sec = std::clamp(release_sec, 0.005f, 30.0f);
}

void AudioMixer::reset_music_intensity() {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    music_director_.intensity_state = MusicIntensity::Calm;
    music_director_.combat_heat = 0.0f;
    music_director_.final_minute_latched = false;
    music_director_.intensity_target = 0.0f;
    music_director_.intensity_now = 0.0f;
}

MusicIntensity AudioMixer::music_intensity() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_director_.intensity_state;
}

float AudioMixer::music_intensity_level() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_director_.intensity_now;
}

std::string AudioMixer::resolved_music_filepath() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_stream_ ? music_stream_->resolved_filepath : std::string();
}

}  // namespace ants::app
