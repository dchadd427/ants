// Pure-CPU tests for the 3D pipeline components that require no GPU or window:
//   - RFC 6234 SHA-256 vectors
//   - ANTS3DPK v1 binary pack reader (valid round-trip + malformed/corrupted rejections)
//   - manifest_3d.json & item_metrics.json parsers + graceful fallback when assets are absent
//   - GLSL 330 Core / 300 ES preprocessor
//   - glTF 2.0 (.glb) rigid-node merger, extras.team_slot tagging, RGBA32F pose texture baker,
//     and root-bone XZ translation stripping (preserving vertical Y lift & rotation)
//   - Optional live verification of local assets/models_3d/ packs when present.
// Runs cleanly under SDL_VIDEO_DRIVER=dummy.

#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    ++g_test_count;
    const int before = g_test_failures;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

using namespace ants::app::render3d;

void push_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void push_u64_le(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

void push_bytes(std::vector<uint8_t>& out, const void* ptr, size_t n) {
    const auto* p = static_cast<const uint8_t*>(ptr);
    out.insert(out.end(), p, p + n);
}

std::vector<uint8_t> build_ants3dpk(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries) {
    size_t toc_bytes = 0u;
    for (const auto& kv : entries) {
        toc_bytes += 4u + 8u + 8u + 32u + kv.first.size();
    }
    const uint64_t data_start = ((16u + toc_bytes) + 7u) & ~uint64_t{7u};

    std::vector<uint64_t> offsets;
    uint64_t cur = data_start;
    for (const auto& kv : entries) {
        cur = (cur + 7u) & ~uint64_t{7u};
        offsets.push_back(cur);
        cur += kv.second.size();
    }

    std::vector<uint8_t> pack;
    push_bytes(pack, "ANTS3DPK", 8u);
    push_u32_le(pack, 1u);
    push_u32_le(pack, static_cast<uint32_t>(entries.size()));

    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& kv = entries[i];
        const auto digest = sha256_bytes(kv.second.data(), kv.second.size());
        push_u32_le(pack, static_cast<uint32_t>(kv.first.size()));
        push_u64_le(pack, offsets[i]);
        push_u64_le(pack, static_cast<uint64_t>(kv.second.size()));
        push_bytes(pack, digest.data(), digest.size());
        push_bytes(pack, kv.first.data(), kv.first.size());
    }
    while (pack.size() < data_start) pack.push_back(0u);
    for (size_t i = 0; i < entries.size(); ++i) {
        while (pack.size() < offsets[i]) pack.push_back(0u);
        push_bytes(pack, entries[i].second.data(), entries[i].second.size());
    }
    return pack;
}

// Builds a valid animated glTF 2.0 .glb with parent "root" + child "thorax",
// three materials exercising extras.team_slot (0, 1, 2), and a "Jump" animation
// moving "root" along (X=3.0, Y=1.25, Z=-2.5) and rotating 90 deg around X.
std::vector<uint8_t> build_animated_rig_glb() {
    const float positions[9] = {0.0f, 0.0f, 0.0f,  1.0f, 0.0f, 0.0f,  0.0f, 1.0f, 0.0f};
    const float normals[9] = {0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f};
    const float uvs[6] = {0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f};
    const uint16_t indices[3] = {0u, 1u, 2u};
    const float key_times[2] = {0.0f, 0.5f};
    const float key_trans[6] = {0.5f, 0.25f, -0.5f,  3.5f, 1.25f, -2.5f};
    const float s45 = 0.70710678f;
    const float key_rot[8] = {0.0f, 0.0f, 0.0f, 1.0f,  s45, 0.0f, 0.0f, s45};

    std::vector<uint8_t> bin;
    const size_t off_pos = bin.size(); push_bytes(bin, positions, sizeof(positions));      // 36
    const size_t off_nrm = bin.size(); push_bytes(bin, normals, sizeof(normals));          // 36
    const size_t off_uv  = bin.size(); push_bytes(bin, uvs, sizeof(uvs));                  // 24
    const size_t off_idx = bin.size(); push_bytes(bin, indices, sizeof(indices));          // 6
    while (bin.size() % 4u != 0u) bin.push_back(0u);
    const size_t off_tim = bin.size(); push_bytes(bin, key_times, sizeof(key_times));      // 8
    const size_t off_trn = bin.size(); push_bytes(bin, key_trans, sizeof(key_trans));      // 24
    const size_t off_rot = bin.size(); push_bytes(bin, key_rot, sizeof(key_rot));          // 32
    while (bin.size() % 4u != 0u) bin.push_back(0u);

    std::string json = "{";
    json += "\"asset\":{\"version\":\"2.0\",\"generator\":\"ants_test\"},";
    json += "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],";
    json += "\"nodes\":[";
    json += "{\"name\":\"root\",\"children\":[1],\"translation\":[0.5,0.25,-0.5]},";
    json += "{\"name\":\"thorax\",\"mesh\":0,\"translation\":[0.0,0.5,0.0]}";
    json += "],";
    json += "\"materials\":[";
    json += "{\"name\":\"mat_fixed\",\"extras\":{\"team_slot\":0},\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.8,0.8,0.8,1.0]}},";
    json += "{\"name\":\"mat_team\",\"extras\":{\"team_slot\":1},\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.2,0.7,0.2,1.0]}},";
    json += "{\"name\":\"chitin_dark\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.1,0.3,0.1,1.0]}}";
    json += "],";
    json += "\"meshes\":[{\"name\":\"m0\",\"primitives\":[";
    json += "{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0},";
    json += "{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":1},";
    json += "{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":2}";
    json += "]}],";
    json += "\"animations\":[{\"name\":\"Jump\",\"samplers\":[";
    json += "{\"input\":4,\"interpolation\":\"LINEAR\",\"output\":5},";
    json += "{\"input\":4,\"interpolation\":\"LINEAR\",\"output\":6}";
    json += "],\"channels\":[";
    json += "{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}},";
    json += "{\"sampler\":1,\"target\":{\"node\":0,\"path\":\"rotation\"}}";
    json += "]}],";
    json += "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}],";
    json += "\"bufferViews\":[";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_pos) + ",\"byteLength\":36},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_nrm) + ",\"byteLength\":36},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_uv)  + ",\"byteLength\":24},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_idx) + ",\"byteLength\":6},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_tim) + ",\"byteLength\":8},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_trn) + ",\"byteLength\":24},";
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_rot) + ",\"byteLength\":32}";
    json += "],";
    json += "\"accessors\":[";
    json += "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},";
    json += "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},";
    json += "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"},";
    json += "{\"bufferView\":3,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"},";
    json += "{\"bufferView\":4,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0.0],\"max\":[0.5]},";
    json += "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},";
    json += "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}";
    json += "]}";
    while (json.size() % 4u != 0u) json.push_back(' ');

    const uint32_t total_len = static_cast<uint32_t>(12u + 8u + json.size() + 8u + bin.size());
    std::vector<uint8_t> glb;
    glb.reserve(total_len);
    push_u32_le(glb, 0x46546C67u);
    push_u32_le(glb, 2u);
    push_u32_le(glb, total_len);
    push_u32_le(glb, static_cast<uint32_t>(json.size()));
    push_u32_le(glb, 0x4E4F534Au);
    push_bytes(glb, json.data(), json.size());
    push_u32_le(glb, static_cast<uint32_t>(bin.size()));
    push_u32_le(glb, 0x004E4942u);
    push_bytes(glb, bin.data(), bin.size());
    return glb;
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== test_model_pack ===\n";

    TEST_CASE("SHA-256 matches standard NIST test vectors") {
        const auto h_empty = sha256_bytes(nullptr, 0u);
        ASSERT_EQ(sha256_hex(h_empty), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

        const char* abc = "abc";
        const auto h_abc = sha256_bytes(reinterpret_cast<const uint8_t*>(abc), 3u);
        ASSERT_EQ(sha256_hex(h_abc), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

        const std::string long_msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        const auto h_long = sha256_bytes(reinterpret_cast<const uint8_t*>(long_msg.data()), long_msg.size());
        ASSERT_EQ(sha256_hex(h_long), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    } TEST_END();

    TEST_CASE("ANTS3DPK v1 round-trips valid packs and rejects corruption") {
        std::vector<std::pair<std::string, std::vector<uint8_t>>> entries = {
            {"alpha.bin", {1, 2, 3, 4, 5}},
            {"beta.txt", {'h', 'e', 'l', 'l', 'o', ' ', '3', 'd'}},
            {"empty.dat", {}}
        };
        const auto raw = build_ants3dpk(entries);

        ModelPack pack;
        std::string err;
        ASSERT_TRUE(pack.load_from_memory(raw, true, &err));
        ASSERT_EQ(pack.entry_count(), 3u);
        ASSERT_TRUE(pack.find("alpha.bin") != nullptr);
        ASSERT_TRUE(pack.find("beta.txt") != nullptr);
        ASSERT_TRUE(pack.find("empty.dat") != nullptr);
        ASSERT_TRUE(pack.find("missing.bin") == nullptr);

        const uint8_t* ptr = nullptr;
        size_t sz = 0u;
        ASSERT_TRUE(pack.read_entry("beta.txt", ptr, sz));
        ASSERT_EQ(sz, 8u);
        ASSERT_EQ(std::string(reinterpret_cast<const char*>(ptr), sz), "hello 3d");

        // 1. Bad magic
        auto bad_magic = raw;
        bad_magic[0] = 'X';
        ASSERT_FALSE(pack.load_from_memory(bad_magic, true, &err));

        // 2. Bad version
        auto bad_ver = raw;
        bad_ver[8] = 2u;
        ASSERT_FALSE(pack.load_from_memory(bad_ver, true, &err));

        // 3. Corrupted payload byte (SHA-256 mismatch)
        auto bad_hash = raw;
        bad_hash.back() ^= 0x55u;
        ASSERT_FALSE(pack.load_from_memory(bad_hash, true, &err));

        // 4. Truncated EOF
        auto trunc = raw;
        trunc.resize(raw.size() - 2u);
        ASSERT_FALSE(pack.load_from_memory(trunc, true, &err));

        // 5. Unsorted TOC keys
        std::vector<std::pair<std::string, std::vector<uint8_t>>> unsorted = {
            {"z_second.bin", {9, 8}},
            {"a_first.bin", {1, 2}}
        };
        ASSERT_FALSE(pack.load_from_memory(build_ants3dpk(unsorted), true, &err));
    } TEST_END();

    TEST_CASE("Manifest & item_metrics parsers decode JSON cleanly and missing dir falls back") {
        const std::string manifest_json =
            "{"
            "\"pack_format\":\"ANTS3DPK\","
            "\"pack_version\":1,"
            "\"kLift\":0.7535541,"
            "\"item_count\":221,"
            "\"total_ant_clips\":88,"
            "\"packs\":{"
            "\"ants\":{\"file\":\"ants_3d.pack\",\"entry_count\":12,\"raw_bytes\":100,\"sha256\":\"aa\"},"
            "\"items\":{\"file\":\"items_3d.pack\",\"entry_count\":222,\"raw_bytes\":200,\"sha256\":\"bb\"}"
            "}"
            "}";
        Manifest3D manifest{};
        std::string err;
        ASSERT_TRUE(parse_manifest_3d(manifest_json, manifest, &err));
        ASSERT_EQ(manifest.pack_format, "ANTS3DPK");
        ASSERT_EQ(manifest.pack_version, 1u);
        ASSERT_NEAR(manifest.k_lift, 0.7535541f, 1e-5f);
        ASSERT_EQ(manifest.packs.size(), 2u);
        ASSERT_EQ(manifest.packs.at("ants").file, "ants_3d.pack");
        ASSERT_EQ(manifest.packs.at("items").entry_count, 222u);

        const std::string metrics_json =
            "{"
            "\"kLift\":0.7535541,"
            "\"items\":{"
            "\"greenhill\":{\"id\":\"GREENHILL\",\"chd_id\":245,\"category\":\"anthill\",\"ox\":2.0,\"oz\":2.0,\"scale\":1.0,\"w_tiles\":4.0,\"h_tiles\":4.0,\"size\":[4.0,2.2,4.0],\"is_plant\":false,\"is_bridge\":false},"
            "\"bridge4\":{\"id\":\"bridge4\",\"chd_id\":37,\"category\":\"bridge\",\"ox\":0.5,\"oz\":0.5,\"scale\":1.05,\"w_tiles\":1.0,\"h_tiles\":1.0,\"size\":[1.0,0.3,1.0],\"is_plant\":false,\"is_bridge\":true}"
            "}"
            "}";
        std::vector<ItemMetric> metrics;
        float k_lift = 0.0f;
        ASSERT_TRUE(parse_item_metrics(metrics_json, metrics, k_lift, &err));
        ASSERT_NEAR(k_lift, 0.7535541f, 1e-5f);
        ASSERT_EQ(metrics.size(), 2u);
        bool saw_hill = false;
        bool saw_bridge = false;
        for (const auto& m : metrics) {
            if (m.key_lower == "greenhill") {
                saw_hill = true;
                ASSERT_EQ(m.id, "GREENHILL");
                ASSERT_EQ(m.chd_id, 245);
                ASSERT_NEAR(m.w_tiles, 4.0f, 1e-4f);
            } else if (m.key_lower == "bridge4") {
                saw_bridge = true;
                ASSERT_EQ(m.id, "bridge4");
                ASSERT_EQ(m.chd_id, 37);
                ASSERT_TRUE(m.is_bridge);
                ASSERT_NEAR(m.scale, 1.05f, 1e-4f);
            }
        }
        ASSERT_TRUE(saw_hill);
        ASSERT_TRUE(saw_bridge);

        ModelPackBundle bundle;
        ASSERT_FALSE(bundle.load_from_dir("/nonexistent/ants_models_3d_dir_404", true, &err));
        ASSERT_FALSE(bundle.valid());
    } TEST_END();

    TEST_CASE("discover_models_3d_dir normalizes trailing separator on program_dir to find ../assets/models_3d") {
        namespace fs = std::filesystem;
        std::random_device rd;
        fs::path scratch;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const fs::path cand = fs::temp_directory_path() /
                ("ants_models_disc_" + std::to_string(static_cast<unsigned>(rd() & 0xFFFFFFu)));
            std::error_code ec;
            if (fs::create_directory(cand, ec) && !ec) {
                scratch = fs::canonical(cand, ec);
                if (ec) scratch = cand;
                break;
            }
        }
        ASSERT_FALSE(scratch.empty());

        struct Cleanup {
            fs::path dir;
            fs::path old_cwd;
            ~Cleanup() {
                std::error_code ec;
                if (!old_cwd.empty()) fs::current_path(old_cwd, ec);
                if (!dir.empty()) fs::remove_all(dir, ec);
            }
        } cleanup{scratch, fs::current_path()};

        const fs::path empty_cwd = scratch / "cwd";
        const fs::path res_dir = scratch / "resources";
        const fs::path bin_dir = res_dir / "bin";
        const fs::path packs_dir = res_dir / "assets" / "models_3d";
        fs::create_directories(empty_cwd);
        fs::create_directories(bin_dir);
        fs::create_directories(packs_dir);

        static constexpr const char* kPackFiles[5] = {
            "manifest_3d.json",
            "textures_3d.pack",
            "ants_3d.pack",
            "items_3d.pack",
            "terrain_3d.pack"
        };
        for (const char* name : kPackFiles) {
            std::ofstream(packs_dir / name, std::ios::binary) << "stub";
        }

        fs::current_path(empty_cwd);

        const std::string with_slash = (bin_dir / "").u8string();
        const std::string found_slash = discover_models_3d_dir({}, {}, with_slash);
        ASSERT_FALSE(found_slash.empty());
        ASSERT_TRUE(fs::equivalent(fs::path(found_slash), packs_dir));

        const std::string with_posix_slash = bin_dir.generic_u8string() + "/";
        const std::string found_posix = discover_models_3d_dir({}, {}, with_posix_slash);
        ASSERT_FALSE(found_posix.empty());
        ASSERT_TRUE(fs::equivalent(fs::path(found_posix), packs_dir));

        const std::string without_slash = bin_dir.u8string();
        const std::string found_noslash = discover_models_3d_dir({}, {}, without_slash);
        ASSERT_FALSE(found_noslash.empty());
        ASSERT_TRUE(fs::equivalent(fs::path(found_noslash), packs_dir));

        // Removing any required pack file must cause discovery to reject the incomplete folder.
        fs::remove(packs_dir / "terrain_3d.pack");
        ASSERT_TRUE(discover_models_3d_dir({}, {}, with_slash).empty());
    } TEST_END();

    TEST_CASE("preprocess_glsl emits #version 330 core for desktop and #version 300 es for WebGL2") {
        const char* body = "void main() { gl_Position = vec4(0.0); }";
        const std::string desk = preprocess_glsl(body, ShaderStage::Fragment, false);
        ASSERT_TRUE(desk.rfind("#version 330 core\n", 0) == 0);
        ASSERT_TRUE(desk.find("precision highp float") == std::string::npos);

        const std::string es = preprocess_glsl(body, ShaderStage::Fragment, true);
        ASSERT_TRUE(es.rfind("#version 300 es\n", 0) == 0);
        ASSERT_TRUE(es.find("precision highp float;") != std::string::npos);
        ASSERT_TRUE(es.find("precision highp sampler2DArray;") != std::string::npos);
    } TEST_END();

    TEST_CASE("bake_glb_cpu merges rigid nodes, extracts team_slot 0/1/2, bakes RGBA32F poses, and strips root XZ") {
        const auto glb = build_animated_rig_glb();
        BakedGltfCpu baked_strip{};
        std::string err;
        ASSERT_TRUE(bake_glb_cpu(glb.data(), glb.size(), true, baked_strip, &err, 20.0f));

        ASSERT_EQ(baked_strip.node_count, 2u);
        ASSERT_EQ(baked_strip.material_count, 3u);
        ASSERT_EQ(baked_strip.vertices.size(), 9u);
        ASSERT_EQ(baked_strip.indices.size(), 9u);
        ASSERT_EQ(baked_strip.batches.size(), 1u);

        // Verify team_slot tagging from extras.team_slot (0, 1) and material name fallback (chitin_dark -> 2)
        ASSERT_EQ(baked_strip.vertices[0].node_idx, 1u);
        ASSERT_EQ(baked_strip.vertices[0].team_slot, 0u);
        ASSERT_EQ(baked_strip.vertices[3].team_slot, 1u);
        ASSERT_EQ(baked_strip.vertices[6].team_slot, 2u);

        // Verify pose texture layout & root XZ stripping on "Jump" clip
        const BakedClip* jump = baked_strip.find_clip("jump");
        ASSERT_TRUE(jump != nullptr);
        ASSERT_GE(jump->frame_count, 10u);
        ASSERT_EQ(baked_strip.pose_rgba32f.size(),
                  static_cast<size_t>(baked_strip.node_count) * 3u * static_cast<size_t>(baked_strip.pose_rows) * 4u);

        const uint32_t last_row = jump->start_row + jump->frame_count - 1u;
        const size_t width_texels = static_cast<size_t>(baked_strip.node_count) * 3u;
        const auto read_node_row = [&](const BakedGltfCpu& b, uint32_t row, uint32_t node, uint32_t mat_row) -> const float* {
            return &b.pose_rgba32f[(static_cast<size_t>(row) * width_texels + static_cast<size_t>(node) * 3u + mat_row) * 4u];
        };

        // Node 0 ("root") at end of Jump with strip_root_xz=true: XZ stays at rest (0.5, -0.5), Y==1.25 (preserved!), 90 deg X rotation preserved!
        const float* r0_strip = read_node_row(baked_strip, last_row, 0u, 0u);
        const float* r1_strip = read_node_row(baked_strip, last_row, 0u, 1u);
        const float* r2_strip = read_node_row(baked_strip, last_row, 0u, 2u);
        ASSERT_NEAR(r0_strip[3], 0.5f, 1e-4f);   // X held at rest (animated drift stripped)
        ASSERT_NEAR(r1_strip[3], 1.25f, 1e-3f);  // Y preserved
        ASSERT_NEAR(r2_strip[3], -0.5f, 1e-4f);  // Z held at rest (animated drift stripped)
        ASSERT_NEAR(r1_strip[2], -1.0f, 1e-2f);  // 90 deg X rotation: Y' = -Z
        ASSERT_NEAR(r2_strip[1], 1.0f, 1e-2f);   // 90 deg X rotation: Z' = +Y

        // With strip_root_xz=false, horizontal XZ translation (3.5, -2.5) IS kept
        BakedGltfCpu baked_keep{};
        ASSERT_TRUE(bake_glb_cpu(glb.data(), glb.size(), false, baked_keep, &err, 20.0f));
        const float* r0_keep = read_node_row(baked_keep, last_row, 0u, 0u);
        const float* r2_keep = read_node_row(baked_keep, last_row, 0u, 2u);
        ASSERT_NEAR(r0_keep[3], 3.5f, 1e-3f);
        ASSERT_NEAR(r2_keep[3], -2.5f, 1e-3f);
    } TEST_END();

    TEST_CASE("bake_glb_cpu tags weather_winter/weather_rain flags, excludes them from bbox, and classifies weather materials") {
        // Synthetic GLB with base "thorax" in [0..1, 0..1, 0..0], oversized "weather_winter_body" (+child "cuff_sub")
        // spanning [-4..+5], and oversized "weather_rain_body" spanning [-6..+7].
        const float pos_base[9] = {0.0f, 0.0f, 0.0f,  1.0f, 0.0f, 0.0f,  0.0f, 1.0f, 0.0f};
        const float pos_wint[9] = {-4.0f, -2.0f, -3.0f,  5.0f, 4.0f, 3.0f,  0.0f, 5.0f, 0.0f};
        const float pos_rain[9] = {-6.0f, -3.0f, -5.0f,  7.0f, 6.0f, 5.0f,  0.0f, 7.0f, 0.0f};
        const float nrm[9]      = {0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f};
        const uint16_t idx[3]   = {0u, 1u, 2u};

        std::vector<uint8_t> bin;
        const size_t off_pb = bin.size(); push_bytes(bin, pos_base, sizeof(pos_base));
        const size_t off_pw = bin.size(); push_bytes(bin, pos_wint, sizeof(pos_wint));
        const size_t off_pr = bin.size(); push_bytes(bin, pos_rain, sizeof(pos_rain));
        const size_t off_nm = bin.size(); push_bytes(bin, nrm, sizeof(nrm));
        const size_t off_ix = bin.size(); push_bytes(bin, idx, sizeof(idx));
        while (bin.size() % 4u != 0u) bin.push_back(0u);

        std::string json = "{";
        json += "\"asset\":{\"version\":\"2.0\",\"generator\":\"ants_weather_test\"},";
        json += "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],";
        json += "\"nodes\":[";
        json += "{\"name\":\"body\",\"mesh\":0,\"children\":[1,3]},";
        json += "{\"name\":\"weather_winter_body\",\"mesh\":1,\"children\":[2]},";
        json += "{\"name\":\"cuff_sub\",\"mesh\":2},";
        json += "{\"name\":\"weather_rain_body\",\"mesh\":3}";
        json += "],";
        json += "\"materials\":[";
        json += "{\"name\":\"chitin_team\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.2,0.7,0.2,1.0]}},";
        json += "{\"name\":\"winter_jacket_team\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.48,0.29,0.16,1.0],\"roughnessFactor\":0.90}},";
        json += "{\"name\":\"winter_jacket_accent\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.29,0.17,0.10,1.0],\"roughnessFactor\":0.92}},";
        json += "{\"name\":\"winter_jacket_fur\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.94,0.88,0.76,1.0],\"roughnessFactor\":0.96}},";
        json += "{\"name\":\"rain_poncho_team\",\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.90,0.70,0.14,1.0],\"roughnessFactor\":0.64}},";
        json += "{\"name\":\"rain_poncho_trim\",\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.13,0.18,0.26,1.0],\"roughnessFactor\":0.68}},";
        json += "{\"name\":\"weather_team_patch\",\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.30,0.62,0.42,1.0],\"roughnessFactor\":0.82},\"extras\":{\"team_slot\":1}}";
        json += "],";
        json += "\"meshes\":[";
        json += "{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":3},\"indices\":4,\"material\":0}]},";
        json += "{\"primitives\":[{\"attributes\":{\"POSITION\":1,\"NORMAL\":3},\"indices\":4,\"material\":1},"
                "{\"attributes\":{\"POSITION\":1,\"NORMAL\":3},\"indices\":4,\"material\":2},"
                "{\"attributes\":{\"POSITION\":1,\"NORMAL\":3},\"indices\":4,\"material\":6}]},";
        json += "{\"primitives\":[{\"attributes\":{\"POSITION\":1,\"NORMAL\":3},\"indices\":4,\"material\":3}]},";
        json += "{\"primitives\":[{\"attributes\":{\"POSITION\":2,\"NORMAL\":3},\"indices\":4,\"material\":4},"
                "{\"attributes\":{\"POSITION\":2,\"NORMAL\":3},\"indices\":4,\"material\":5},"
                "{\"attributes\":{\"POSITION\":2,\"NORMAL\":3},\"indices\":4,\"material\":6}]}";
        json += "],";
        json += "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}],";
        json += "\"bufferViews\":[";
        json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_pb) + ",\"byteLength\":36},";
        json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_pw) + ",\"byteLength\":36},";
        json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_pr) + ",\"byteLength\":36},";
        json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_nm) + ",\"byteLength\":36},";
        json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(off_ix) + ",\"byteLength\":6}";
        json += "],";
        json += "\"accessors\":[";
        json += "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},";
        json += "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},";
        json += "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},";
        json += "{\"bufferView\":3,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},";
        json += "{\"bufferView\":4,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}";
        json += "]}";
        while (json.size() % 4u != 0u) json.push_back(' ');

        const uint32_t total_len = static_cast<uint32_t>(12u + 8u + json.size() + 8u + bin.size());
        std::vector<uint8_t> glb;
        glb.reserve(total_len);
        push_u32_le(glb, 0x46546C67u);
        push_u32_le(glb, 2u);
        push_u32_le(glb, total_len);
        push_u32_le(glb, static_cast<uint32_t>(json.size()));
        push_u32_le(glb, 0x4E4F534Au);
        push_bytes(glb, json.data(), json.size());
        push_u32_le(glb, static_cast<uint32_t>(bin.size()));
        push_u32_le(glb, 0x004E4942u);
        push_bytes(glb, bin.data(), bin.size());

        BakedGltfCpu baked{};
        std::string err;
        ASSERT_TRUE(bake_glb_cpu(glb.data(), glb.size(), true, baked, &err));
        ASSERT_EQ(baked.material_count, 7u);

        // Clean base bbox MUST exclude both oversized weather_winter_* and weather_rain_* meshes
        ASSERT_NEAR(baked.bbox_min[0], 0.0f, 1e-4f);
        ASSERT_NEAR(baked.bbox_min[1], 0.0f, 1e-4f);
        ASSERT_NEAR(baked.bbox_max[0], 1.0f, 1e-4f);
        ASSERT_NEAR(baked.bbox_max[1], 1.0f, 1e-4f);

        // Verify matKind classification: cloth/fur (4.0) for winter_jacket_* & weather_team_patch, glossy waterproof (1.0) for rain_poncho_*
        ASSERT_NEAR(baked.material_ubo.pbr[1][3], 4.0f, 1e-4f);
        ASSERT_NEAR(baked.material_ubo.pbr[2][3], 4.0f, 1e-4f);
        ASSERT_NEAR(baked.material_ubo.pbr[3][3], 4.0f, 1e-4f);
        ASSERT_NEAR(baked.material_ubo.pbr[4][3], 1.0f, 1e-4f);
        ASSERT_NEAR(baked.material_ubo.pbr[5][3], 1.0f, 1e-4f);
        ASSERT_NEAR(baked.material_ubo.pbr[6][3], 4.0f, 1e-4f);

        size_t base_v = 0u, winter_v = 0u, rain_v = 0u;
        bool winter_slot1 = false, winter_slot2 = false, winter_slot0 = false;
        bool rain_slot1 = false, rain_slot0 = false;
        for (const RigidVertex& rv : baked.vertices) {
            const bool is_w = (rv.flags & kRigidFlagWeatherWinter) != 0u;
            const bool is_r = (rv.flags & kRigidFlagWeatherRain) != 0u;
            ASSERT_FALSE(is_w && is_r);
            if (is_w) {
                ++winter_v;
                if (rv.team_slot == 1u) winter_slot1 = true;
                if (rv.team_slot == 2u) winter_slot2 = true;
                if (rv.team_slot == 0u) winter_slot0 = true;
            } else if (is_r) {
                ++rain_v;
                if (rv.team_slot == 1u) rain_slot1 = true;
                if (rv.team_slot == 0u) rain_slot0 = true;
            } else {
                ++base_v;
            }
        }
        ASSERT_EQ(base_v, 3u);
        ASSERT_EQ(winter_v, 12u);  // includes weather_team_patch + child "cuff_sub" inheriting weather_winter_* from parent
        ASSERT_EQ(rain_v, 9u);
        ASSERT_TRUE(winter_slot0 && winter_slot1 && !winter_slot2);
        ASSERT_TRUE(rain_slot0 && rain_slot1);
    } TEST_END();

    const std::string local_dir = discover_models_3d_dir({}, {});
    if (!local_dir.empty()) {
        TEST_CASE("Local assets/models_3d packs pass full SHA-256 verification and CPU pose bake") {
            ModelPackBundle bundle;
            std::string err;
            ASSERT_TRUE(bundle.load_from_dir(local_dir, true, &err));
            ASSERT_TRUE(bundle.valid());
            ASSERT_EQ(bundle.ants_pack().entry_count(), 12u);
            ASSERT_GE(bundle.item_metrics().size(), 220u);
            ASSERT_TRUE(bundle.terrain_pack().find("ground.png") != nullptr);
            ASSERT_TRUE(bundle.terrain_pack().find("ground_masks.png") != nullptr);

            // Verify all 6 ant classes (BOTH LOD0 and LOD1) bake cleanly with 127 clips,
            // nonzero winter jacket (flags & 4u) & rain poncho (flags & 8u) geometry,
            // valid team_slot & matKind assignments, <= 32 materials, and clean base bbox_min/bbox_max.
            static constexpr const char* kAntClasses[6] = {
                "worker", "bomber", "fire", "thief", "combat", "swimmer"
            };
            static constexpr const char* kLods[2] = {"lod0", "lod1"};
            size_t total_clips = 0u;
            for (const char* cls : kAntClasses) {
                float lod0_min_y = 0.0f;
                float lod0_max_y = 0.0f;
                for (int li = 0; li < 2; ++li) {
                    const std::string name = std::string("ant_") + cls + "_" + kLods[li] + ".glb";
                    const uint8_t* ptr = nullptr;
                    size_t sz = 0u;
                    ASSERT_TRUE(bundle.ants_pack().read_entry(name, ptr, sz));
                    BakedGltfCpu cpu{};
                    ASSERT_TRUE(bake_glb_cpu(ptr, sz, true, cpu, &err));
                    ASSERT_GT(cpu.vertices.size(), 0u);
                    ASSERT_GT(cpu.pose_rows, 1u);
                    ASSERT_TRUE(cpu.find_clip("walk") != nullptr);
                    ASSERT_TRUE(cpu.find_clip("carrywalk") != nullptr);
                    ASSERT_TRUE(cpu.find_clip("carryidle") != nullptr);
                    ASSERT_TRUE(cpu.find_clip("death1") != nullptr);
                    ASSERT_LE(cpu.material_count, kMaxMaterialsPerAsset);

                    size_t winter_verts = 0u;
                    size_t rain_verts = 0u;
                    bool winter_slot0 = false, winter_slot1 = false, winter_slot2 = false;
                    bool rain_slot0 = false, rain_slot1 = false;
                    float base_min[3] = {1e9f, 1e9f, 1e9f};
                    float base_max[3] = {-1e9f, -1e9f, -1e9f};
                    bool saw_base_bound = false;
                    for (const RigidVertex& rv : cpu.vertices) {
                        ASSERT_LE(rv.team_slot, 2u);
                        ASSERT_LT(rv.mat_idx, cpu.material_count);
                        const bool is_w = (rv.flags & kRigidFlagWeatherWinter) != 0u;
                        const bool is_r = (rv.flags & kRigidFlagWeatherRain) != 0u;
                        ASSERT_FALSE(is_w && is_r);
                        if (is_w) {
                            ++winter_verts;
                            if (rv.team_slot == 0u) winter_slot0 = true;
                            else if (rv.team_slot == 1u) winter_slot1 = true;
                            else if (rv.team_slot == 2u) winter_slot2 = true;
                        } else if (is_r) {
                            ++rain_verts;
                            if (rv.team_slot == 0u) rain_slot0 = true;
                            else if (rv.team_slot == 1u) rain_slot1 = true;
                        } else {
                            // Recompute clean rest-pose base bounds from row 0 of pose_rgba32f
                            const float* np = cpu.pose_rgba32f.data() + static_cast<size_t>(rv.node_idx) * 12u;
                            const float sx_len = std::sqrt(np[0] * np[0] + np[4] * np[4] + np[8] * np[8]);
                            if (sx_len > 0.01f) {
                                const float wx = np[0] * rv.px + np[1] * rv.py + np[2] * rv.pz + np[3];
                                const float wy = np[4] * rv.px + np[5] * rv.py + np[6] * rv.pz + np[7];
                                const float wz = np[8] * rv.px + np[9] * rv.py + np[10] * rv.pz + np[11];
                                base_min[0] = std::min(base_min[0], wx); base_max[0] = std::max(base_max[0], wx);
                                base_min[1] = std::min(base_min[1], wy); base_max[1] = std::max(base_max[1], wy);
                                base_min[2] = std::min(base_min[2], wz); base_max[2] = std::max(base_max[2], wz);
                                saw_base_bound = true;
                            }
                        }
                    }
                    ASSERT_GT(winter_verts, 100u);
                    ASSERT_GT(rain_verts, 100u);
                    ASSERT_TRUE(winter_slot0);
                    ASSERT_TRUE(winter_slot1);   // Part F9: team-colored weather_team_patch back emblem & hood accents
                    ASSERT_FALSE(winter_slot2);
                    ASSERT_TRUE(rain_slot0);
                    ASSERT_TRUE(rain_slot1);     // Part F9: team-colored weather_team_patch back emblem & hood accents
                    ASSERT_TRUE(saw_base_bound);

                    // Clean base bbox_min/bbox_max must match base-only geometry identically (weather excluded!)
                    for (int k = 0; k < 3; ++k) {
                        ASSERT_NEAR(cpu.bbox_min[static_cast<size_t>(k)], base_min[k], 1e-4f);
                        ASSERT_NEAR(cpu.bbox_max[static_cast<size_t>(k)], base_max[k], 1e-4f);
                    }
                    // Grounded at y ~= 0 with clean upright ant height
                    ASSERT_NEAR(cpu.bbox_min[1], 0.0f, 0.02f);
                    ASSERT_GT(cpu.bbox_max[1], 0.70f);
                    ASSERT_LT(cpu.bbox_max[1], 1.40f);
                    if (li == 0) {
                        lod0_min_y = cpu.bbox_min[1];
                        lod0_max_y = cpu.bbox_max[1];
                        total_clips += cpu.clips.size();
                    } else {
                        ASSERT_NEAR(cpu.bbox_min[1], lod0_min_y, 0.03f);
                        ASSERT_NEAR(cpu.bbox_max[1], lod0_max_y, 0.08f);
                    }

                    if (name == "ant_fire_lod0.glb" || name == "ant_bomber_lod0.glb") {
                        // Showcase Fire and Bomber (> 16 mats) must never silently truncate bomb_charge (>= 16) to team_slot 1.
                        ASSERT_GT(cpu.material_count, 16u);
                        bool saw_magenta_fixed = false;
                        for (uint32_t mi = 16u; mi < cpu.material_count; ++mi) {
                            const float r = cpu.material_ubo.base_color[mi][0];
                            const float g = cpu.material_ubo.base_color[mi][1];
                            const float b = cpu.material_ubo.base_color[mi][2];
                            if (r > 0.55f && g < 0.05f && b > 0.20f) {
                                for (const RigidVertex& rv : cpu.vertices) {
                                    if (rv.mat_idx == mi) {
                                        ASSERT_EQ(rv.team_slot, 0u);
                                        saw_magenta_fixed = true;
                                        break;
                                    }
                                }
                            }
                        }
                        ASSERT_TRUE(saw_magenta_fixed);
                    }
                }
            }
            ASSERT_EQ(total_clips, 127u);

            // Verify all 4 redesigned 1998-inspired planted team bombs pack cleanly with team_slot 1 (barrel+collar),
            // team_slot 2 (dark foot/trim), AND fixed team_slot 0 hot-magenta explosive charge cap!
            static constexpr const char* kTeamBombs[4] = {
                "greenbomb.glb", "redbomb.glb", "bluebomb.glb", "blackbomb.glb"
            };
            for (const char* bname : kTeamBombs) {
                const uint8_t* bptr = nullptr;
                size_t bsz = 0u;
                ASSERT_TRUE(bundle.items_pack().read_entry(bname, bptr, bsz));
                BakedGltfCpu bcpu{};
                ASSERT_TRUE(bake_glb_cpu(bptr, bsz, false, bcpu, &err));
                ASSERT_GT(bcpu.vertices.size(), 0u);
                ASSERT_TRUE(bcpu.find_clip("idle") != nullptr);
                ASSERT_LE(bcpu.material_count, kMaxMaterialsPerAsset);
                bool saw_slot1 = false;
                bool saw_slot2 = false;
                bool saw_magenta_charge_fixed = false;
                for (const RigidVertex& rv : bcpu.vertices) {
                    if (rv.team_slot == 1u) saw_slot1 = true;
                    if (rv.team_slot == 2u) saw_slot2 = true;
                    if (rv.team_slot == 0u && rv.mat_idx < bcpu.material_count) {
                        const float r = bcpu.material_ubo.base_color[rv.mat_idx][0];
                        const float g = bcpu.material_ubo.base_color[rv.mat_idx][1];
                        const float b = bcpu.material_ubo.base_color[rv.mat_idx][2];
                        if (r > 0.55f && g < 0.06f && b > 0.25f) {
                            saw_magenta_charge_fixed = true;
                        }
                    }
                }
                ASSERT_TRUE(saw_slot1);
                ASSERT_TRUE(saw_slot2);
                ASSERT_TRUE(saw_magenta_charge_fixed);
            }
        } TEST_END();
    } else {
        std::cout << "  [SKIP] local assets/models_3d not present; skipping real-pack CPU verification\n";
    }

    std::cout << "test_model_pack: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
