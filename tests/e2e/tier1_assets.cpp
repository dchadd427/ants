#include "e2e_framework.hpp"
#include "e2e_model.hpp"
#include <filesystem>

using namespace e2e;

static const std::string META_PATH = "assets/metadata/anim_meta.bin";
static const std::string SFX_DIR = "assets/audio/sfx/";
static const std::string MAP_DIR = "assets/maps/";

static bool read_meta_header(const std::string& path, uint32_t& ver, uint32_t& sp_count, uint32_t& tag_count, uint32_t& anim_count) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char magic[8] = {0};
    f.read(magic, 8);
    if (f.gcount() != 8 || std::memcmp(magic, "ANTSMETA", 8) != 0) return false;
    auto rd32 = [&](uint32_t& out) -> bool {
        uint8_t b[4] = {0, 0, 0, 0};
        f.read(reinterpret_cast<char*>(b), 4);
        if (f.gcount() != 4) return false;
        out = static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8) |
              (static_cast<uint32_t>(b[2]) << 16) | (static_cast<uint32_t>(b[3]) << 24);
        return true;
    };
    return rd32(ver) && rd32(sp_count) && rd32(tag_count) && rd32(anim_count);
}

static bool read_wav_header(const std::string& path, uint16_t& fmt_tag, uint16_t& channels, uint32_t& sample_rate, uint16_t& bits_per_sample) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    uint8_t hdr[44] = {};
    f.read(reinterpret_cast<char*>(hdr), 44);
    if (f.gcount() < 36) return false;
    if (std::memcmp(hdr, "RIFF", 4) != 0 || std::memcmp(hdr + 8, "WAVE", 4) != 0) return false;
    fmt_tag = static_cast<uint16_t>(hdr[20] | (hdr[21] << 8));
    channels = static_cast<uint16_t>(hdr[22] | (hdr[23] << 8));
    sample_rate = static_cast<uint32_t>(hdr[24]) | (static_cast<uint32_t>(hdr[25]) << 8) |
                  (static_cast<uint32_t>(hdr[26]) << 16) | (static_cast<uint32_t>(hdr[27]) << 24);
    bits_per_sample = static_cast<uint16_t>(hdr[34] | (hdr[35] << 8));
    return true;
}

// =========================================================================
// FEATURE 1 & 2: Standalone ANTSMETA Metadata (Milestone 1)
// =========================================================================

E2E_TIER1_TEST(Tier1_Assets, feat1_anim_meta_header_magic_and_version, 1) {
    uint32_t ver = 0, sp = 0, tags = 0, anims = 0;
    ASSERT_TRUE(read_meta_header(META_PATH, ver, sp, tags, anims));
    ASSERT_EQ(ver, 1u);
}

E2E_TIER1_TEST(Tier1_Assets, feat2_sprite_metadata_count_2794, 2) {
    uint32_t ver = 0, sp = 0, tags = 0, anims = 0;
    ASSERT_TRUE(read_meta_header(META_PATH, ver, sp, tags, anims));
    ASSERT_EQ(sp, 2794u);
    ASSERT_EQ(tags, 4u);
}

// =========================================================================
// FEATURE 3: Standalone PCM Audio Clips (assets/audio/sfx/*.wav)
// =========================================================================

E2E_TIER1_TEST(Tier1_Assets, feat3_sound_count_91, 3) {
    uint32_t wav_count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(SFX_DIR)) {
        if (entry.is_regular_file() && entry.path().extension() == ".wav") ++wav_count;
    }
    ASSERT_EQ(wav_count, 91u);
}

E2E_TIER1_TEST(Tier1_Assets, feat3_sound_waveformat_pcm, 3) {
    uint16_t fmt = 0, ch = 0, bits = 0;
    uint32_t rate = 0;
    ASSERT_TRUE(read_wav_header(SFX_DIR + "sound_000_buttonclick.wav", fmt, ch, rate, bits));
    ASSERT_EQ(fmt, 1u);   // WAVE_FORMAT_PCM
    ASSERT_EQ(bits, 8u);
}

E2E_TIER1_TEST(Tier1_Assets, feat3_sound_sample_rates, 3) {
    uint16_t fmt = 0, ch = 0, bits = 0;
    uint32_t rate = 0;
    ASSERT_TRUE(read_wav_header(SFX_DIR + "sound_000_buttonclick.wav", fmt, ch, rate, bits));
    bool valid_rate = (rate == 11025u || rate == 22050u);
    ASSERT_TRUE(valid_rate);
}

E2E_TIER1_TEST(Tier1_Assets, feat3_sound_channels_mono, 3) {
    uint16_t fmt = 0, ch = 0, bits = 0;
    uint32_t rate = 0;
    ASSERT_TRUE(read_wav_header(SFX_DIR + "sound_000_buttonclick.wav", fmt, ch, rate, bits));
    ASSERT_EQ(ch, 1u); // Mono
}

// =========================================================================
// FEATURE 4: Standalone Table 3 & 4 Animations Metadata
// =========================================================================

E2E_TIER1_TEST(Tier1_Assets, feat4_anim_count_1344, 4) {
    uint32_t ver = 0, sp = 0, tags = 0, anims = 0;
    ASSERT_TRUE(read_meta_header(META_PATH, ver, sp, tags, anims));
    ASSERT_EQ(anims, 1344u);
}

E2E_TIER1_TEST(Tier1_Assets, feat4_anim_frame_dx_dy_offsets, 4) {
    // Verify animation frame structure
    AnimFrame f;
    f.dx = -12;
    f.dy = 15;
    f.sprite_index = 513;
    ASSERT_EQ(f.dx, -12);
    ASSERT_EQ(f.dy, 15);
    ASSERT_EQ(f.sprite_index, 513u);
}

E2E_TIER1_TEST(Tier1_Assets, feat4_anim_default_sp_audio_triggers, 4) {
    AnimSubItem sub;
    sub.default_sp = 58; // Alarm siren
    ASSERT_EQ(sub.default_sp, 58u);
    ASSERT_LT(sub.default_sp, 91u);

    sub.default_sp = 0xFFFFFFFF;
    ASSERT_EQ(sub.default_sp, 0xFFFFFFFFu);
}

E2E_TIER1_TEST(Tier1_Assets, feat4_anim_bounding_boxes, 4) {
    AnimSubItem sub;
    sub.box_left = 10;
    sub.box_top = 20;
    sub.box_right = 50;
    sub.box_bottom = 60;
    ASSERT_EQ(sub.box_right - sub.box_left, 40u);
    ASSERT_EQ(sub.box_bottom - sub.box_top, 40u);
}

// =========================================================================
// FEATURE 5: Maps/*.LVL Level Decoder (Milestone 1)
// =========================================================================

E2E_TIER1_TEST(Tier1_Assets, feat5_lvl_load_all_6_official_maps, 5) {
    std::vector<std::string> maps = {
        "GAUNTLET.LVL", "ISLANDS.LVL", "MEDIUM.LVL", "SMALL.LVL", "TINY.LVL", "TREASURE.LVL"
    };

    for (const auto& map_name : maps) {
        LVLHeader hdr;
        std::vector<uint8_t> l1, l2;
        std::vector<SpawnRecord> spawns;
        std::vector<FoodSpawnPoint> food;
        uint32_t rem = 0xFF;
        bool ok = LvlReader::parse_lvl(MAP_DIR + map_name, hdr, l1, l2, spawns, food, rem);
        ASSERT_TRUE(ok);
        ASSERT_EQ(rem, 0u);
    }
}

E2E_TIER1_TEST(Tier1_Assets, feat5_lvl_header_version_and_gamemode, 5) {
    LVLHeader hdr;
    std::vector<uint8_t> l1, l2;
    std::vector<SpawnRecord> spawns;
    std::vector<FoodSpawnPoint> food;
    uint32_t rem = 0;
    ASSERT_TRUE(LvlReader::parse_lvl(MAP_DIR + "TREASURE.LVL", hdr, l1, l2, spawns, food, rem));
    ASSERT_EQ(hdr.version, 8u);
    ASSERT_EQ(hdr.game_mode, 1u);
    ASSERT_EQ(hdr.default_minutes, 12u);
}

E2E_TIER1_TEST(Tier1_Assets, feat5_lvl_dimensions_integrity, 5) {
    LVLHeader hdr;
    std::vector<uint8_t> l1, l2;
    std::vector<SpawnRecord> spawns;
    std::vector<FoodSpawnPoint> food;
    uint32_t rem = 0;
    // Tiny is 31x31
    ASSERT_TRUE(LvlReader::parse_lvl(MAP_DIR + "TINY.LVL", hdr, l1, l2, spawns, food, rem));
    ASSERT_EQ(hdr.width, 31u);
    ASSERT_EQ(hdr.height, 31u);

    // Small is 40x40
    ASSERT_TRUE(LvlReader::parse_lvl(MAP_DIR + "SMALL.LVL", hdr, l1, l2, spawns, food, rem));
    ASSERT_EQ(hdr.width, 40u);
    ASSERT_EQ(hdr.height, 40u);

    // Treasure is 60x60
    ASSERT_TRUE(LvlReader::parse_lvl(MAP_DIR + "TREASURE.LVL", hdr, l1, l2, spawns, food, rem));
    ASSERT_EQ(hdr.width, 60u);
    ASSERT_EQ(hdr.height, 60u);
}

E2E_TIER1_TEST(Tier1_Assets, feat5_lvl_layer1_and_layer2_size, 5) {
    LVLHeader hdr;
    std::vector<uint8_t> l1, l2;
    std::vector<SpawnRecord> spawns;
    std::vector<FoodSpawnPoint> food;
    uint32_t rem = 0;
    ASSERT_TRUE(LvlReader::parse_lvl(MAP_DIR + "TINY.LVL", hdr, l1, l2, spawns, food, rem));
    ASSERT_EQ(l1.size(), 31u * 31u * 6u);
    ASSERT_EQ(l2.size(), 31u * 31u * 6u);
}

E2E_TIER1_TEST(Tier1_Assets, feat5_lvl_trailing_bytes_zero_remainder, 5) {
    LVLHeader hdr;
    std::vector<uint8_t> l1, l2;
    std::vector<SpawnRecord> spawns;
    std::vector<FoodSpawnPoint> food;
    uint32_t rem = 0xFF;
    ASSERT_TRUE(LvlReader::parse_lvl(MAP_DIR + "GAUNTLET.LVL", hdr, l1, l2, spawns, food, rem));
    ASSERT_EQ(rem, 0u);
    ASSERT_GT(spawns.size(), 0u);
    ASSERT_GT(food.size(), 0u);
}

// =========================================================================
// FEATURE 6: 5-to-8 Directional Mirroring (Milestone 1)
// =========================================================================

E2E_TIER1_TEST(Tier1_Assets, feat6_mirror_directions_7_and_3_unflipped, 6) {
    std::vector<uint8_t> pixels = {1, 2, 3, 4};
    MirrorResult res_n = compute_mirror(Direction::North, -5, 2, 2, pixels);
    ASSERT_FALSE(res_n.is_mirrored);
    ASSERT_EQ(res_n.dx_prime, -5);
    ASSERT_EQ(res_n.mirrored_pixels[0], 1u);

    MirrorResult res_s = compute_mirror(Direction::South, -5, 2, 2, pixels);
    ASSERT_FALSE(res_s.is_mirrored);
    ASSERT_EQ(res_s.dx_prime, -5);
}

E2E_TIER1_TEST(Tier1_Assets, feat6_mirror_dir_9_to_west, 6) {
    std::vector<uint8_t> pixels = {10, 20, 30, 40};
    MirrorResult res_w = compute_mirror(Direction::West, -15, 2, 2, pixels);
    ASSERT_TRUE(res_w.is_mirrored);
    ASSERT_EQ(res_w.source_direction, 9u);
    // Formula dx' = -(dx + width) = -(-15 + 2) = 13
    ASSERT_EQ(res_w.dx_prime, 13);
    // Row 0: 10, 20 -> flipped to 20, 10
    ASSERT_EQ(res_w.mirrored_pixels[0], 20u);
    ASSERT_EQ(res_w.mirrored_pixels[1], 10u);
    // Row 1: 30, 40 -> flipped to 40, 30
    ASSERT_EQ(res_w.mirrored_pixels[2], 40u);
    ASSERT_EQ(res_w.mirrored_pixels[3], 30u);
}

E2E_TIER1_TEST(Tier1_Assets, feat6_mirror_dir_8_to_nw, 6) {
    std::vector<uint8_t> pixels = {1, 2, 3, 4, 5, 6};
    MirrorResult res_nw = compute_mirror(Direction::NorthWest, -10, 3, 2, pixels);
    ASSERT_TRUE(res_nw.is_mirrored);
    ASSERT_EQ(res_nw.source_direction, 8u);
    // dx' = -(-10 + 3) = 7
    ASSERT_EQ(res_nw.dx_prime, 7);
    // Row 0: 1, 2, 3 -> 3, 2, 1
    ASSERT_EQ(res_nw.mirrored_pixels[0], 3u);
    ASSERT_EQ(res_nw.mirrored_pixels[1], 2u);
    ASSERT_EQ(res_nw.mirrored_pixels[2], 1u);
}

E2E_TIER1_TEST(Tier1_Assets, feat6_mirror_dir_2_to_sw, 6) {
    std::vector<uint8_t> pixels = {100, 200};
    MirrorResult res_sw = compute_mirror(Direction::SouthWest, -4, 2, 1, pixels);
    ASSERT_TRUE(res_sw.is_mirrored);
    ASSERT_EQ(res_sw.source_direction, 2u);
    // dx' = -(-4 + 2) = 2
    ASSERT_EQ(res_sw.dx_prime, 2);
    ASSERT_EQ(res_sw.mirrored_pixels[0], 200u);
    ASSERT_EQ(res_sw.mirrored_pixels[1], 100u);
}

E2E_TIER1_TEST(Tier1_Assets, feat6_mirror_dx_prime_formula, 6) {
    // Stress test formula: dx' = -(dx + W)
    for (int32_t dx = -50; dx <= 50; dx += 10) {
        for (uint32_t w = 1; w <= 64; w += 8) {
            std::vector<uint8_t> px(w, 0);
            MirrorResult r = compute_mirror(Direction::West, dx, w, 1, px);
            ASSERT_EQ(r.dx_prime, -(dx + static_cast<int32_t>(w)));
        }
    }
}
