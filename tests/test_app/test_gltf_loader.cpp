// Pure-CPU tests for vendored cgltf v1.14 (.glb parsing & validation) and extended 8-bit PNG decoding
// (RGB color_type=2, Grayscale color_type=0, Grayscale+Alpha color_type=4, and RGBA color_type=6).
// Runs cleanly under SDL_VIDEO_DRIVER=dummy with no GPU or window required.

#include "../../src/ants_app/render3d/anthill_ambient.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/items_3d.hpp"
#include "cgltf.h"
#include "test_assert.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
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

void push_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void push_u32_be(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void push_bytes(std::vector<uint8_t>& out, const void* ptr, size_t n) {
    const auto* p = static_cast<const uint8_t*>(ptr);
    out.insert(out.end(), p, p + n);
}

// Builds a self-contained valid glTF 2.0 binary (.glb) containing one triangle mesh, material, and named node.
std::vector<uint8_t> build_synthetic_glb() {
    const float positions[9] = {
        0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f
    };
    const float normals[9] = {
        0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 1.0f
    };
    const float uvs[6] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f
    };
    const uint16_t indices[3] = {0u, 1u, 2u};

    std::vector<uint8_t> bin;
    push_bytes(bin, positions, sizeof(positions));  // offset 0, len 36
    push_bytes(bin, normals, sizeof(normals));      // offset 36, len 36
    push_bytes(bin, uvs, sizeof(uvs));              // offset 72, len 24
    push_bytes(bin, indices, sizeof(indices));      // offset 96, len 6
    while (bin.size() % 4u != 0u) bin.push_back(0u);  // pad to 104 bytes

    std::string json =
        "{"
        "\"asset\":{\"version\":\"2.0\",\"generator\":\"ants_test\"},"
        "\"scene\":0,"
        "\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"thorax\",\"mesh\":0,\"translation\":[1.5,2.5,-3.0]}],"
        "\"materials\":[{\"name\":\"chitin_team\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.25,0.75,0.5,1.0],\"metallicFactor\":0.1,\"roughnessFactor\":0.6}}],"
        "\"meshes\":[{\"name\":\"ant_tri\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}],"
        "\"buffers\":[{\"byteLength\":104}],"
        "\"bufferViews\":["
            "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":72,\"byteLength\":24,\"target\":34962},"
            "{\"buffer\":0,\"byteOffset\":96,\"byteLength\":6,\"target\":34963}"
        "],"
        "\"accessors\":["
            "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
            "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
            "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"},"
            "{\"bufferView\":3,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}"
        "]"
        "}";
    while (json.size() % 4u != 0u) json.push_back(' ');

    const uint32_t total_len = static_cast<uint32_t>(12u + 8u + json.size() + 8u + bin.size());
    std::vector<uint8_t> glb;
    glb.reserve(total_len);
    push_u32_le(glb, 0x46546C67u);  // "glTF"
    push_u32_le(glb, 2u);
    push_u32_le(glb, total_len);
    push_u32_le(glb, static_cast<uint32_t>(json.size()));
    push_u32_le(glb, 0x4E4F534Au);  // "JSON"
    push_bytes(glb, json.data(), json.size());
    push_u32_le(glb, static_cast<uint32_t>(bin.size()));
    push_u32_le(glb, 0x004E4942u);  // "BIN\0"
    push_bytes(glb, bin.data(), bin.size());
    return glb;
}

uint32_t crc32_chunk(const char type[4], const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    auto feed = [&](uint8_t b) {
        crc ^= b;
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1u) != 0u ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    };
    for (int i = 0; i < 4; ++i) feed(static_cast<uint8_t>(type[i]));
    for (size_t i = 0; i < len; ++i) feed(data[i]);
    return crc ^ 0xFFFFFFFFu;
}

void append_chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& body) {
    push_u32_be(out, static_cast<uint32_t>(body.size()));
    push_bytes(out, type, 4);
    if (!body.empty()) push_bytes(out, body.data(), body.size());
    push_u32_be(out, crc32_chunk(type, body.data(), body.size()));
}

int paeth_pred(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

// Encodes raw channel bytes (bpp = 1, 2, 3, or 4) into a valid PNG using specified per-row filter types.
std::vector<uint8_t> build_png(int32_t w, int32_t h, uint8_t color_type, size_t bpp,
                               const std::vector<uint8_t>& pixels,
                               const std::vector<uint8_t>& row_filters,
                               uint8_t bit_depth = 8, uint8_t interlace = 0) {
    const size_t stride = static_cast<size_t>(w) * bpp;
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (stride + 1u));
    for (int32_t y = 0; y < h; ++y) {
        const uint8_t f = row_filters[static_cast<size_t>(y) % row_filters.size()];
        raw.push_back(f);
        const uint8_t* cur = pixels.data() + static_cast<size_t>(y) * stride;
        const uint8_t* prev = y > 0 ? pixels.data() + static_cast<size_t>(y - 1) * stride : nullptr;
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? cur[i - bpp] : 0;
            const int b = prev != nullptr ? prev[i] : 0;
            const int c = (prev != nullptr && i >= bpp) ? prev[i - bpp] : 0;
            int pred = 0;
            if (f == 1) pred = a;
            else if (f == 2) pred = b;
            else if (f == 3) pred = (a + b) / 2;
            else if (f == 4) pred = paeth_pred(a, b, c);
            raw.push_back(static_cast<uint8_t>((static_cast<int>(cur[i]) - pred) & 0xFF));
        }
    }

    const std::vector<uint8_t> zdata = ants::app::zlib_compress(raw.data(), raw.size());
    std::vector<uint8_t> png = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    std::vector<uint8_t> ihdr;
    push_u32_be(ihdr, static_cast<uint32_t>(w));
    push_u32_be(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(bit_depth);
    ihdr.push_back(color_type);
    ihdr.push_back(0u);
    ihdr.push_back(0u);
    ihdr.push_back(interlace);
    append_chunk(png, "IHDR", ihdr);
    append_chunk(png, "IDAT", zdata);
    append_chunk(png, "IEND", {});
    return png;
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== test_gltf_loader ===\n";

    TEST_CASE("Only owned footprint tiles discover a model and contribute to its fog lighting") {
        using namespace ants::app;
        using namespace ants::app::render3d;
        ants::sim::WorldState world{};
        world.width = 6u;
        world.height = 2u;
        world.fog_of_war_enabled = true;
        world.fog_tactical = true;
        world.cells.resize(12u);
        world.cells[4].anchor_x = 0;
        world.cells[4].anchor_y = 0;
        SceneStructure object{};
        object.team_or_kind = 2u;
        const auto evaluate = [&]() { return evaluate_structure_fog(world, object, 0u); };
        for (auto kind : {SceneStructureKind::Food, SceneStructureKind::StaticObject,
                          SceneStructureKind::Anthill, SceneStructureKind::Bridge}) {
            object.kind = kind;
            world.fog_visibility.assign(12u, 0u);
            world.fog_visibility[1] = 2u;  // Unrelated neighbor beside the hidden anchor.
            ASSERT_TRUE(!evaluate().visible);
            world.fog_visibility[4] = 1u;  // Owned body at the scan limit.
            ASSERT_TRUE(evaluate().visible);
            ASSERT_EQ(evaluate().instance_flags, 0.25f);
            world.fog_visibility[4] = 2u;
            ASSERT_TRUE(evaluate().visible);
            ASSERT_EQ(evaluate().instance_flags, 0.75f);
            world.fog_visibility[0] = 1u;
            ASSERT_EQ(evaluate().instance_flags, 0.50f);
            world.fog_visibility[4] = 0u;
            ASSERT_EQ(evaluate().instance_flags, 0.25f);
        }
        world.fog_visibility.assign(12u, 0u);
        object.kind = SceneStructureKind::Anthill;
        object.team_or_kind = 0u;
        ASSERT_TRUE(evaluate().visible);
        ASSERT_EQ(evaluate().instance_flags, 0.75f);
        object.team_or_kind = 1u;
        ASSERT_TRUE(!evaluate().visible);
        world.player_alliances[0] = 1u;
        world.player_alliances[1] = 0u;
        ASSERT_TRUE(evaluate().visible);
        ASSERT_EQ(evaluate().instance_flags, 0.75f);
        for (auto kind : {SceneStructureKind::FireWall, SceneStructureKind::Bomb,
                          SceneStructureKind::Lunchbox, SceneStructureKind::PowerUp}) {
            object.kind = kind;
            ASSERT_TRUE(evaluate().visible);
            ASSERT_EQ(evaluate().instance_flags, 1.0f);
        }
        // Negative anchor coordinates must never match unanchored (-1,-1) empty cells.
        world.fog_visibility.assign(12u, 2u);
        SceneStructure invalid_anchor{};
        invalid_anchor.kind = SceneStructureKind::Food;
        invalid_anchor.anchor_col = -1;
        invalid_anchor.anchor_row = -1;
        ASSERT_TRUE(!evaluate_structure_fog(world, invalid_anchor, 0u).visible);
    } TEST_END();

    TEST_CASE("Plant roots and anchor-only snapshots respect tactical, classic and disabled fog") {
        using namespace ants::app::render3d;
        ants::sim::WorldState world{};
        world.width = 2u;
        world.height = 1u;
        world.fog_of_war_enabled = true;
        world.fog_tactical = true;
        world.fog_visibility = {0u, 2u};
        const auto plant = [&]() { return evaluate_cell_fog(world, 0, 0); };
        const auto prop = [&]() { return evaluate_structure_fog(world, {}, 0u); };
        ASSERT_TRUE(!plant().visible && !prop().visible);
        world.fog_visibility[0] = 1u;
        ASSERT_TRUE(plant().visible && prop().visible);
        ASSERT_EQ(plant().instance_flags, 0.25f);
        ASSERT_EQ(prop().instance_flags, 0.25f);
        world.fog_visibility[0] = 2u;
        ASSERT_EQ(plant().instance_flags, 0.75f);
        world.fog_tactical = false;
        world.fog_revealed = {0u, 1u};
        ASSERT_TRUE(!plant().visible && !prop().visible);
        world.fog_revealed[0] = 1u;
        ASSERT_TRUE(plant().visible && prop().visible);
        ASSERT_EQ(plant().instance_flags, 0.75f);
        ASSERT_EQ(prop().instance_flags, 0.75f);
        world.fog_revealed.clear();
        world.fog_of_war_enabled = false;
        ASSERT_TRUE(plant().visible && prop().visible);
        ASSERT_EQ(plant().instance_flags, 0.0f);
        ASSERT_EQ(prop().instance_flags, 0.0f);
        for (float active : {0.0f, 0.5f, 1.0f}) {
            const float flag = encode_cohesive_fog_flag(active);
            ASSERT_TRUE(flag > 0.05f && flag < 0.95f);
            ASSERT_TRUE(flag > -0.5f && flag < 1.5f);
        }
    } TEST_END();

    TEST_CASE("cgltf parses and validates synthetic GLB triangle with material and node") {
        const std::vector<uint8_t> glb = build_synthetic_glb();
        cgltf_options opts{};
        cgltf_data* data = nullptr;
        ASSERT_EQ(cgltf_parse(&opts, glb.data(), glb.size(), &data), cgltf_result_success);
        ASSERT_TRUE(data != nullptr);
        ASSERT_EQ(cgltf_load_buffers(&opts, data, nullptr), cgltf_result_success);
        ASSERT_EQ(cgltf_validate(data), cgltf_result_success);

        ASSERT_EQ(data->meshes_count, size_t{1});
        ASSERT_EQ(data->materials_count, size_t{1});
        ASSERT_EQ(data->nodes_count, size_t{1});
        ASSERT_TRUE(data->nodes[0].name != nullptr);
        ASSERT_EQ(std::string(data->nodes[0].name), "thorax");
        ASSERT_TRUE(data->nodes[0].has_translation != 0);
        ASSERT_NEAR(data->nodes[0].translation[0], 1.5f, 1e-5f);
        ASSERT_NEAR(data->nodes[0].translation[1], 2.5f, 1e-5f);
        ASSERT_NEAR(data->nodes[0].translation[2], -3.0f, 1e-5f);

        ASSERT_TRUE(data->materials[0].name != nullptr);
        ASSERT_EQ(std::string(data->materials[0].name), "chitin_team");
        ASSERT_TRUE(data->materials[0].has_pbr_metallic_roughness != 0);
        ASSERT_NEAR(data->materials[0].pbr_metallic_roughness.base_color_factor[0], 0.25f, 1e-5f);
        ASSERT_NEAR(data->materials[0].pbr_metallic_roughness.base_color_factor[1], 0.75f, 1e-5f);
        ASSERT_NEAR(data->materials[0].pbr_metallic_roughness.base_color_factor[2], 0.50f, 1e-5f);
        ASSERT_NEAR(data->materials[0].pbr_metallic_roughness.base_color_factor[3], 1.00f, 1e-5f);

        const cgltf_mesh& mesh = data->meshes[0];
        ASSERT_EQ(std::string(mesh.name), "ant_tri");
        ASSERT_EQ(mesh.primitives_count, size_t{1});
        const cgltf_primitive& prim = mesh.primitives[0];
        ASSERT_TRUE(prim.indices != nullptr);
        ASSERT_EQ(prim.indices->count, size_t{3});
        ASSERT_EQ(cgltf_accessor_read_index(prim.indices, 0), size_t{0});
        ASSERT_EQ(cgltf_accessor_read_index(prim.indices, 1), size_t{1});
        ASSERT_EQ(cgltf_accessor_read_index(prim.indices, 2), size_t{2});

        const cgltf_accessor* pos = nullptr;
        const cgltf_accessor* nrm = nullptr;
        const cgltf_accessor* uv = nullptr;
        for (size_t i = 0; i < prim.attributes_count; ++i) {
            if (prim.attributes[i].type == cgltf_attribute_type_position) pos = prim.attributes[i].data;
            if (prim.attributes[i].type == cgltf_attribute_type_normal) nrm = prim.attributes[i].data;
            if (prim.attributes[i].type == cgltf_attribute_type_texcoord) uv = prim.attributes[i].data;
        }
        ASSERT_TRUE(pos != nullptr && nrm != nullptr && uv != nullptr);
        float pvals[9] = {};
        ASSERT_EQ(cgltf_accessor_unpack_floats(pos, pvals, 9), size_t{9});
        ASSERT_NEAR(pvals[3], 1.0f, 1e-5f);
        ASSERT_NEAR(pvals[7], 1.0f, 1e-5f);
        float uvvals[6] = {};
        ASSERT_EQ(cgltf_accessor_unpack_floats(uv, uvvals, 6), size_t{6});
        ASSERT_NEAR(uvvals[2], 1.0f, 1e-5f);
        ASSERT_NEAR(uvvals[5], 1.0f, 1e-5f);

        cgltf_free(data);
    } TEST_END();

    TEST_CASE("cgltf rejects truncated and malformed GLB cleanly") {
        const std::vector<uint8_t> good = build_synthetic_glb();
        cgltf_options opts{};
        cgltf_data* data = nullptr;
        ASSERT_NE(cgltf_parse(&opts, good.data(), 8, &data), cgltf_result_success);
        ASSERT_TRUE(data == nullptr);

        std::vector<uint8_t> bad = good;
        bad[0] = 'X';
        ASSERT_NE(cgltf_parse(&opts, bad.data(), bad.size(), &data), cgltf_result_success);
        ASSERT_TRUE(data == nullptr);
    } TEST_END();

    TEST_CASE("PNG decoder handles 8-bit RGB (color_type=2) across all 5 filters and encode_png_rgb round-trip") {
        const int32_t w = 11, h = 7;
        std::vector<uint8_t> rgb(static_cast<size_t>(w * h * 3));
        for (int32_t y = 0; y < h; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                const size_t idx = static_cast<size_t>(y * w + x) * 3u;
                rgb[idx + 0] = static_cast<uint8_t>((x * 23 + y * 7) & 0xFF);
                rgb[idx + 1] = static_cast<uint8_t>((x * 11 + y * 31 + 17) & 0xFF);
                rgb[idx + 2] = static_cast<uint8_t>((x * 5 + y * 19 + 99) & 0xFF);
            }
        }
        const std::vector<uint8_t> png = build_png(w, h, 2, 3, rgb, {0, 1, 2, 3, 4});
        ants::app::DecodedImage out;
        ASSERT_TRUE(ants::app::decode_png_rgba(png.data(), png.size(), out));
        ASSERT_EQ(out.width, w);
        ASSERT_EQ(out.height, h);
        ASSERT_EQ(out.rgba.size(), static_cast<size_t>(w * h * 4));
        for (int32_t i = 0; i < w * h; ++i) {
            ASSERT_EQ(out.rgba[static_cast<size_t>(i) * 4u + 0u], rgb[static_cast<size_t>(i) * 3u + 0u]);
            ASSERT_EQ(out.rgba[static_cast<size_t>(i) * 4u + 1u], rgb[static_cast<size_t>(i) * 3u + 1u]);
            ASSERT_EQ(out.rgba[static_cast<size_t>(i) * 4u + 2u], rgb[static_cast<size_t>(i) * 3u + 2u]);
            ASSERT_EQ(out.rgba[static_cast<size_t>(i) * 4u + 3u], uint8_t{255});
        }

        // Prefix row decode for RGB
        ants::app::DecodedImage prefix;
        ASSERT_TRUE(ants::app::decode_png_rgba(png.data(), png.size(), prefix, 3));
        ASSERT_EQ(prefix.width, w);
        ASSERT_EQ(prefix.height, 3);
        ASSERT_TRUE(std::equal(prefix.rgba.begin(), prefix.rgba.end(), out.rgba.begin()));

        // Independent round-trip with project's own encode_png_rgb()
        const std::string enc = ants::app::encode_png_rgb(rgb.data(), w, h);
        ASSERT_FALSE(enc.empty());
        ants::app::DecodedImage dec;
        ASSERT_TRUE(ants::app::decode_png_rgba(reinterpret_cast<const uint8_t*>(enc.data()), enc.size(), dec));
        ASSERT_EQ(dec.rgba, out.rgba);
    } TEST_END();

    TEST_CASE("PNG decoder handles 8-bit Grayscale (0) and Grayscale+Alpha (4) across all 5 filters") {
        const int32_t w = 9, h = 6;
        std::vector<uint8_t> gray(static_cast<size_t>(w * h));
        std::vector<uint8_t> ga(static_cast<size_t>(w * h * 2));
        for (int32_t y = 0; y < h; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y * w + x);
                gray[i] = static_cast<uint8_t>((x * 29 + y * 13 + 7) & 0xFF);
                ga[i * 2u + 0u] = gray[i];
                ga[i * 2u + 1u] = static_cast<uint8_t>((x * 17 + y * 41) & 0xFF);
            }
        }

        const std::vector<uint8_t> png_g = build_png(w, h, 0, 1, gray, {0, 1, 2, 3, 4});
        ants::app::DecodedImage out_g;
        ASSERT_TRUE(ants::app::decode_png_rgba(png_g.data(), png_g.size(), out_g));
        ASSERT_EQ(out_g.width, w);
        ASSERT_EQ(out_g.height, h);
        for (size_t i = 0; i < static_cast<size_t>(w * h); ++i) {
            ASSERT_EQ(out_g.rgba[i * 4u + 0u], gray[i]);
            ASSERT_EQ(out_g.rgba[i * 4u + 1u], gray[i]);
            ASSERT_EQ(out_g.rgba[i * 4u + 2u], gray[i]);
            ASSERT_EQ(out_g.rgba[i * 4u + 3u], uint8_t{255});
        }

        const std::vector<uint8_t> png_ga = build_png(w, h, 4, 2, ga, {4, 3, 2, 1, 0});
        ants::app::DecodedImage out_ga;
        ASSERT_TRUE(ants::app::decode_png_rgba(png_ga.data(), png_ga.size(), out_ga));
        ASSERT_EQ(out_ga.width, w);
        ASSERT_EQ(out_ga.height, h);
        for (size_t i = 0; i < static_cast<size_t>(w * h); ++i) {
            ASSERT_EQ(out_ga.rgba[i * 4u + 0u], ga[i * 2u + 0u]);
            ASSERT_EQ(out_ga.rgba[i * 4u + 1u], ga[i * 2u + 0u]);
            ASSERT_EQ(out_ga.rgba[i * 4u + 2u], ga[i * 2u + 0u]);
            ASSERT_EQ(out_ga.rgba[i * 4u + 3u], ga[i * 2u + 1u]);
        }

        // Prefix decode for Grayscale+Alpha
        ants::app::DecodedImage pref_ga;
        ASSERT_TRUE(ants::app::decode_png_rgba(png_ga.data(), png_ga.size(), pref_ga, 2));
        ASSERT_EQ(pref_ga.height, 2);
        ASSERT_TRUE(std::equal(pref_ga.rgba.begin(), pref_ga.rgba.end(), out_ga.rgba.begin()));
    } TEST_END();

    TEST_CASE("PNG decoder rejects unsupported color types, non-8-bit depths, and interlaced streams") {
        const std::vector<uint8_t> px(4 * 4 * 3, 0x80u);
        ants::app::DecodedImage out;

        const std::vector<uint8_t> indexed = build_png(4, 4, 3, 1, std::vector<uint8_t>(16, 0u), {0});
        ASSERT_FALSE(ants::app::decode_png_rgba(indexed.data(), indexed.size(), out));
        ASSERT_TRUE(out.rgba.empty());

        const std::vector<uint8_t> depth16 = build_png(4, 4, 2, 3, px, {0}, 16, 0);
        ASSERT_FALSE(ants::app::decode_png_rgba(depth16.data(), depth16.size(), out));

        const std::vector<uint8_t> interlaced = build_png(4, 4, 2, 3, px, {0}, 8, 1);
        ASSERT_FALSE(ants::app::decode_png_rgba(interlaced.data(), interlaced.size(), out));
    } TEST_END();

    TEST_CASE("Anthill Enter and Hatch stay full size, centered and hidden only at depth") {
        using namespace ants::app::render3d;
        const auto hill = make_anthill_surface(4, 7, 0);
        for (const bool hatch : {false, true}) {
            for (int i = 0; i <= 1000; ++i) {
                const float u = static_cast<float>(i) / 1000.0f;
                const auto pose = eval_anthill_burrow_pose(hill, 4.5f, 7.5f, 0.16f, u, hatch);
                ASSERT_EQ(pose.scale_mul, 1.0f);
                ASSERT_TRUE(std::isfinite(pose.wx) && std::isfinite(pose.wz) && std::isfinite(pose.hill_y));
                ASSERT_TRUE(pose.burrow_depth >= 0.0f && pose.burrow_depth <= 1.0f);
                ASSERT_EQ(pose.wx, hill.crater_wx);
                ASSERT_EQ(pose.wz, hill.crater_wz);
                ASSERT_EQ(pose.hill_y, kHillCraterRimY + 0.02f - 0.12f * pose.burrow_depth);
                if (hatch ? i <= 280 : (i >= 360 && i <= 640)) ASSERT_TRUE(pose.burrow_depth > 0.94f);
                if (hatch ? i >= 310 : (i <= 340 || i >= 660)) ASSERT_TRUE(pose.burrow_depth <= 0.94f);
                if (i == 1000 || (!hatch && i == 0)) ASSERT_EQ(pose.hill_y, kHillCraterRimY + 0.02f);

                // Halfway up the approach, smoothstep gives exactly half the offset.
                const auto offset = eval_anthill_burrow_pose(hill, 5.2f, 7.5f, 0.16f, u, hatch);
                if (i == 1000 || (!hatch && i == 0)) {
                    ASSERT_TRUE(std::abs(offset.wx - 0.5f * (5.2f + hill.crater_wx)) < 1e-5f);
                    ASSERT_TRUE(std::abs(offset.wz - 0.5f * (7.66f + hill.crater_wz)) < 1e-5f);
                }
                if (hatch ? i <= 600 : (i >= 180 && i <= 820)) {
                    ASSERT_EQ(offset.wx, hill.crater_wx);
                    ASSERT_EQ(offset.wz, hill.crater_wz);
                }
            }
        }
    } TEST_END();

    std::cout << "Summary: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
