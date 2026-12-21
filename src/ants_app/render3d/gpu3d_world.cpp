// Epic #339 Stage 2 Milestone C: live gameplay world on the SDL_GPU 3D RHI (see gpu3d_world.hpp).

#include "ants_app/render3d/gpu3d_world.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>

#include "ants_sim/map_hazard.hpp"
#include <unordered_set>

#include "ants_app/png_decode.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/model_pack.hpp"

namespace ants::app::render3d::gpu {
namespace {

constexpr float kTile = 32.0f;
constexpr uint32_t kTerrainAlbedoSize = 256u;
constexpr uint32_t kSignatureRecheckFrames = 60u;

// Same CHD ids as ItemsRenderer3D.
constexpr int32_t kHillChdId[4] = {248, 247, 246, 245};
constexpr int32_t kBombChdId[4] = {130, 129, 132, 131};
constexpr int32_t kPowerupChdId[6] = {-1, 64, 66, 63, 62, 65};
constexpr int32_t kFirewallChdId = 134;
constexpr int32_t kLunchboxChdId = 356;

constexpr const char* kAntClassNames[kGpuWorldAntClasses] = {"worker", "bomber", "fire", "thief", "combat", "swimmer"};
constexpr float kAntClassScaleMul[kGpuWorldAntClasses] = {1.015f, 0.985f, 0.960f, 0.985f, 0.945f, 0.960f};

uint64_t cell_key(int32_t c, int32_t r) noexcept {
    return (static_cast<uint64_t>(static_cast<uint32_t>(c)) << 32) | static_cast<uint32_t>(r);
}

float hash01(uint32_t v) noexcept {
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    v ^= v >> 16;
    return static_cast<float>(v & 0xFFFFu) / 65535.0f;
}

bool contains_ci(const std::string& s, const char* needle) noexcept {
    const size_t n = std::strlen(needle);
    if (n == 0u || s.size() < n) return false;
    for (size_t i = 0; i + n <= s.size(); ++i) {
        size_t k = 0;
        while (k < n && std::tolower(static_cast<unsigned char>(s[i + k])) == static_cast<unsigned char>(needle[k])) ++k;
        if (k == n) return true;
    }
    return false;
}

Mat4f translate_y(float dy) noexcept {
    Mat4f m = mat4_identity();
    m[13] = dy;
    return m;
}

}  // namespace

struct Gpu3DWorldRenderer::MeshGpu {
    GpuBuffer vb;
    GpuBuffer ib;
    uint32_t index_count{0};
    GpuTexture pose;
    uint32_t pose_rows{0};
    GpuTexture albedo;
    std::vector<Gpu3DClip> clips;
    std::array<float, 3> bbox_min{0.0f, 0.0f, 0.0f};
    std::array<float, 3> bbox_max{0.0f, 0.0f, 0.0f};
    bool glb{false};
    bool overhead{false};
    Gpu3DModelLayer layer{Gpu3DModelLayer::Ground};
    GpuBuffer inst;
    uint32_t inst_cap{0};
    std::vector<Gpu3DModelInstance> pending;
    bool active{false};

    const Gpu3DClip* find_clip(const char* key) const noexcept {
        for (const Gpu3DClip& c : clips) {
            if (c.key == key) return &c;
        }
        return nullptr;
    }
};

struct Gpu3DWorldRenderer::Impl {
    ModelPackBundle bundle;
    bool packs{false};
    std::array<std::unique_ptr<MeshGpu>, kGpuWorldAntClasses> ants{};
    std::array<bool, kGpuWorldAntClasses> ant_tried{};
    std::unordered_map<int32_t, std::unique_ptr<MeshGpu>> items;
    std::unordered_set<int32_t> failed_items;
    std::array<std::unique_ptr<MeshGpu>, static_cast<size_t>(Gpu3DItemShape::Count)> shapes{};
    std::unique_ptr<MeshGpu> canyon_deck;
    std::unique_ptr<MeshGpu> canyon_piers;
    std::vector<int32_t> surround_grass_ids;
    std::vector<int32_t> surround_rock_ids;
    std::vector<int32_t> surround_flower_ids;
    bool surround_ids_ready{false};
    std::unordered_map<std::string, DecodedImage> texture_cache;
    std::vector<MeshGpu*> active;
    std::unordered_set<uint64_t> emitted;

    void reset_frame() {
        for (MeshGpu* m : active) {
            m->pending.clear();
            m->active = false;
        }
        active.clear();
        emitted.clear();
    }

    void push(MeshGpu* m, const Gpu3DModelInstance& inst) {
        if (m == nullptr) return;
        if (!m->active) {
            m->active = true;
            active.push_back(m);
        }
        m->pending.push_back(inst);
    }

    void ensure_surround_ids() {
        if (surround_ids_ready) return;
        surround_ids_ready = true;
        if (!packs) return;
        const auto& metrics = bundle.item_metrics();
        for (size_t i = 0u; i < metrics.size(); ++i) {
            const std::string& k = metrics[i].key_lower;
            if (k.rfind("grass", 0u) == 0u && surround_grass_ids.size() < 4u) {
                surround_grass_ids.push_back(static_cast<int32_t>(i));
            } else if ((k.rfind("rock", 0u) == 0u || k.rfind("stone", 0u) == 0u || k.rfind("pebble", 0u) == 0u) &&
                       surround_rock_ids.size() < 4u) {
                surround_rock_ids.push_back(static_cast<int32_t>(i));
            } else if ((k.rfind("flower", 0u) == 0u || k.rfind("clover", 0u) == 0u) && surround_flower_ids.size() < 3u) {
                surround_flower_ids.push_back(static_cast<int32_t>(i));
            }
        }
    }

    const DecodedImage* texture(const std::string& uri) {
        auto it = texture_cache.find(uri);
        if (it != texture_cache.end()) return it->second.width > 0 ? &it->second : nullptr;
        DecodedImage img;
        const uint8_t* data = nullptr;
        size_t size = 0u;
        if (!bundle.textures_pack().read_entry(uri, data, size) || !decode_png_rgba(data, size, img)) img = DecodedImage{};
        auto ins = texture_cache.emplace(uri, std::move(img));
        return ins.first->second.width > 0 ? &ins.first->second : nullptr;
    }

    // Bakes a GLB to the RHI layout and packs decoded base-color PNGs into a per-mesh 2D texture array.
    bool bake(const uint8_t* glb, size_t size, bool strip_root_xz, float fps, Gpu3DMeshCpu& out,
              Gpu3DTextureArrayCpu& out_tex) {
        BakedGltfCpu cpu{};
        if (!bake_glb_cpu(glb, size, strip_root_xz, cpu, nullptr, fps)) return false;
        std::vector<DecodedImage> embedded(cpu.embedded_pngs.size());
        std::vector<Gpu3DBakeTexture> tex(cpu.material_count);
        for (uint32_t m = 0; m < cpu.material_count && m < kMaxMaterialsPerAsset; ++m) {
            const BakedMatTexRef& ref = cpu.material_tex_refs[m];
            const DecodedImage* img = nullptr;
            if (ref.emb_base >= 0 && static_cast<size_t>(ref.emb_base) < cpu.embedded_pngs.size()) {
                DecodedImage& e = embedded[static_cast<size_t>(ref.emb_base)];
                if (e.width == 0) {
                    const auto& png = cpu.embedded_pngs[static_cast<size_t>(ref.emb_base)];
                    if (!decode_png_rgba(png.data(), png.size(), e)) e = DecodedImage{};
                }
                if (e.width > 0) img = &e;
            } else if (!ref.base_uri.empty()) {
                img = texture(ref.base_uri);
            }
            if (img != nullptr) tex[m] = Gpu3DBakeTexture{img->width, img->height, img->rgba.data()};
        }
        return convert_baked_glb(cpu, tex, out, &out_tex);
    }

    int32_t resolve_item(int32_t anim_id, const ants::assets::AssetArchive* archive) const {
        if (!packs || anim_id < 0) return -1;
        const int32_t by_id = bundle.find_item_index_by_chd_id(anim_id);
        if (by_id >= 0) return by_id;
        if (archive != nullptr && static_cast<size_t>(anim_id) < archive->animation_count()) {
            return bundle.find_item_index_by_name(archive->get_animation(static_cast<uint32_t>(anim_id)).name);
        }
        return -1;
    }
};

Gpu3DWorldRenderer::Gpu3DWorldRenderer() : impl_(std::make_unique<Impl>()) {}

Gpu3DWorldRenderer::~Gpu3DWorldRenderer() { shutdown(); }

bool Gpu3DWorldRenderer::using_model_packs() const noexcept { return impl_ && impl_->packs; }

bool Gpu3DWorldRenderer::init(SDL_GPUDevice* shared_device, SDL_GPUTextureFormat composite_format,
                              const std::string& data_root, const std::string& models_dir, std::string* error_out) {
    shutdown();
    if (!device_.attach(shared_device)) {
        last_error_ = "Gpu3DDevice::attach: " + device_.last_error();
        if (error_out != nullptr) *error_out = last_error_;
        return false;
    }
    return finish_init(composite_format, data_root, models_dir, error_out);
}

bool Gpu3DWorldRenderer::init_headless(const char* driver, bool debug_mode, SDL_GPUTextureFormat composite_format,
                                       const std::string& data_root, const std::string& models_dir,
                                       std::string* error_out) {
    shutdown();
    if (!device_.create_headless(driver, debug_mode)) {
        last_error_ = "Gpu3DDevice::create_headless: " + device_.last_error();
        if (error_out != nullptr) *error_out = last_error_;
        return false;
    }
    return finish_init(composite_format, data_root, models_dir, error_out);
}

// Publish only complete sets. A damaged replacement must leave the previous bindings valid.
bool Gpu3DWorldRenderer::load_photos(const std::string& dir) {
    if (dir.empty() || !device_.raw()) return false;
    const std::string root = dir + "/";
    std::ifstream hdr(root + "garden_hdri_512x256.rgbf", std::ios::binary);
    uint32_t dims[2]{};
    if (!hdr.read(reinterpret_cast<char*>(dims), sizeof(dims)) || dims[0] != 512u || dims[1] != 256u) return false;
    constexpr size_t pixels = 512u * 256u;
    std::vector<float> rgb(pixels * 3u);
    if (!hdr.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size() * sizeof(float)))) {
        return false;
    }
    // Filterable HDR on Metal as well as Vulkan and D3D12. Radiance is non-negative.
    std::vector<uint16_t> rgba(pixels * 4u, 0x3c00u);
    for (size_t j = 0; j < rgb.size(); ++j) {
        if (!std::isfinite(rgb[j])) return false;
        const float v = std::clamp(rgb[j], 0.0f, 65504.0f);
        int exponent = 0;
        const float fraction = std::frexp(v, &exponent);
        const int bits = v < 0x1p-14f ? static_cast<int>(v * 0x1p24f + 0.5f)
                                     : (exponent + 13) * 1024 + static_cast<int>(fraction * 2048.0f + 0.5f);
        rgba[j / 3u * 4u + j % 3u] = static_cast<uint16_t>(bits);
    }
    Gpu3DPhotoSet next;
    Gpu3DTextureDesc d{};
    d.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;  // SDL generates mip chains with filtered blits.
    d.width = dims[0];
    d.height = dims[1];
    d.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    d.levels = 10u;
    d.name = "garden radiance";
    next.garden = device_.create_texture(d);
    if (!next.garden || !device_.upload_texture(next.garden, 0u, rgba.data(), rgba.size() * sizeof(uint16_t)) ||
        !device_.generate_mips(next.garden)) return false;

    d.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    d.layers = 4u;
    d.width = d.height = 2048u;
    d.levels = 12u;
    const auto plates = [&](GpuTexture& tex, const char* suffix, bool srgb) {
        d.format = srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        d.name = suffix;
        tex = device_.create_texture(d);
        if (!tex) return false;
        uint32_t layer = 0;
        for (const char* material : {"sand", "mud", "grass", "chitin"}) {
            std::ifstream file(root + material + suffix, std::ios::binary | std::ios::ate);
            const std::streamsize bytes = file.tellg();
            if (bytes <= 0 || bytes > 32 * 1024 * 1024) return false;
            file.seekg(0);
            std::vector<uint8_t> data(static_cast<size_t>(bytes));
            DecodedImage img;
            if (!file.read(reinterpret_cast<char*>(data.data()), bytes) ||
                !decode_png_rgba(data.data(), data.size(), img) || img.width != 2048 || img.height != 2048 ||
                !device_.upload_texture(tex, layer++, img.rgba.data(), img.rgba.size())) return false;
        }
        return device_.generate_mips(tex);
    };
    if (!plates(next.albedo, "_albedo.png", true) || !plates(next.normal, "_normal.png", false) ||
        !plates(next.rh, "_rh.png", false)) return false;
    photos_ = std::move(next);
    SDL_Log("SDL_GPU loaded 4 x 2048 photo materials and garden HDRI");
    return true;
}

bool Gpu3DWorldRenderer::finish_init(SDL_GPUTextureFormat composite_format, const std::string& data_root,
                                     const std::string& models_dir, std::string* error_out) {
    composite_format_ = composite_format;
    if (!scene_.init(device_, composite_format)) {
        last_error_ = "Gpu3DSceneRenderer::init: " + scene_.last_error();
        if (error_out != nullptr) *error_out = last_error_;
        shutdown();
        return false;
    }
    // Procedural 8-layer Hyperrealism terrain albedo (grass, dirt, rock, sand, mud, slate, canyon mesa, moss).
    Gpu3DTextureDesc td{};
    td.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    td.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    td.width = kTerrainAlbedoSize;
    td.height = kTerrainAlbedoSize;
    td.layers = kGpuWorldTerrainLayers;
    td.name = "gpu3d_world_terrain_albedo";
    terrain_albedo_ = device_.create_texture(td);
    if (!terrain_albedo_) {
        last_error_ = "terrain albedo: " + device_.last_error();
        if (error_out != nullptr) *error_out = last_error_;
        shutdown();
        return false;
    }
    for (uint32_t l = 0u; l < kGpuWorldTerrainLayers; ++l) {
        const std::vector<uint8_t> px = make_terrain_albedo_layer(l, kTerrainAlbedoSize);
        if (!device_.upload_texture(terrain_albedo_, l, px.data(), px.size())) {
            last_error_ = "terrain albedo upload: " + device_.last_error();
            if (error_out != nullptr) *error_out = last_error_;
            shutdown();
            return false;
        }
    }
    // GLB packs are optional: without them every mesh is procedural.
    const std::string dir = discover_models_3d_dir(data_root, models_dir);
    if (!dir.empty()) {
        std::string pack_err;
        impl_->packs = impl_->bundle.load_from_dir(dir, false, &pack_err);
        if (!impl_->packs) impl_->bundle.clear();
    }
    frame_.materials = world_material_table();
    set_team_colors(team_overrides_);
    initialized_ = true;
    terrain_dirty_ = true;
    last_error_.clear();
    return true;
}

void Gpu3DWorldRenderer::shutdown() noexcept {
    if (device_.valid()) device_.wait_idle();
    batches_.clear();
    frame_.models = nullptr;
    frame_.model_count = 0u;
    if (impl_) {
        impl_->active.clear();
        impl_->ants = {};
        impl_->ant_tried = {};
        impl_->items.clear();
        impl_->failed_items.clear();
        impl_->shapes = {};
        impl_->canyon_deck.reset();
        impl_->canyon_piers.reset();
        impl_->surround_grass_ids.clear();
        impl_->surround_rock_ids.clear();
        impl_->surround_flower_ids.clear();
        impl_->surround_ids_ready = false;
        impl_->texture_cache.clear();
        impl_->bundle.clear();
        impl_->packs = false;
    }
    height_tex_.reset();
    material_tex_.reset();
    photos_ = {};
    terrain_albedo_.reset();
    scene_.shutdown();
    device_.shutdown();
    heightfield_ = Gpu3DHeightfield{};
    decks_ = {};
    ant_anchors_.clear();
    initialized_ = false;
    terrain_dirty_ = true;
}

void Gpu3DWorldRenderer::on_level_changed() noexcept {
    terrain_dirty_ = true;
    ant_anchors_.clear();
}

void Gpu3DWorldRenderer::set_team_colors(const CustomTeamColors& overrides) noexcept {
    team_overrides_ = overrides;
    const auto ubo = team_colors::build_ubo_linear(overrides);
    for (size_t i = 0; i < 4u; ++i) frame_.team_colors[i] = Vec3f{ubo[i][0], ubo[i][1], ubo[i][2]};
}

const ants::sim::MovingPlatform* Gpu3DWorldRenderer::on_deck(float wx_tiles, float wz_tiles) const noexcept {
    if (!heightfield_.canyon) return nullptr;
    const int col = static_cast<int>(std::floor(wx_tiles));
    const int row = static_cast<int>(std::floor(wz_tiles));
    for (const auto& p : decks_) {
        if (p.contains(col, row)) return &p;
    }
    return nullptr;
}

float Gpu3DWorldRenderer::deck_offset(float wx_tiles, float wz_tiles) const noexcept {
    const ants::sim::MovingPlatform* p = on_deck(wx_tiles, wz_tiles);
    return p != nullptr ? motion_.offset(*p, static_cast<size_t>(p - decks_.data())) : 0.0f;
}

float Gpu3DWorldRenderer::sample_sim_elevation(float wx_tiles, float wz_tiles) const noexcept {
    if (!heightfield_.has_elevation) return 0.0f;
    if (heightfield_.canyon) {
        for (const auto& p : decks_) {
            const float dx = wx_tiles - static_cast<float>(p.x256) / 256.0f;
            const float dz = wz_tiles - static_cast<float>(p.row);
            if (dx >= 0.0f && dx < static_cast<float>(ants::sim::MovingPlatform::width) &&
                dz >= 0.0f && dz < static_cast<float>(ants::sim::MovingPlatform::depth)) {
                return kGpuWorldCanyonRim;
            }
        }
        const int edge = ants::sim::MovingPlatform::bank(static_cast<int>(wz_tiles));
        return (wx_tiles < static_cast<float>(edge) || wx_tiles >= static_cast<float>(44 - edge)) ? kGpuWorldCanyonRim
                                                                                                  : 0.0f;
    }
    return heightfield_.sample_gameplay(wx_tiles, wz_tiles);
}

OverlayProjection::Point Gpu3DWorldRenderer::ground_point(int32_t px, int32_t py) const noexcept {
    const float wx = static_cast<float>(px) / kTile;
    const float wz = static_cast<float>(py) / kTile;
    return overlay_.project(wx, sample_sim_elevation(wx, wz), wz);
}

OverlayProjection::Point Gpu3DWorldRenderer::ant_point(uint32_t id, int32_t px, int32_t py) const noexcept {
    const auto it = ant_anchors_.find(id);
    return it != ant_anchors_.end() ? overlay_.project(it->second.x, it->second.y, it->second.z) : ground_point(px, py);
}

bool Gpu3DWorldRenderer::upload_mesh(const Gpu3DMeshCpu& cpu, const Gpu3DTextureArrayCpu* textures, MeshGpu& out,
                                     const char* name) {
    if (!cpu.valid()) return false;
    const uint32_t vbytes = static_cast<uint32_t>(cpu.vertices.size() * sizeof(Gpu3DModelVertex));
    const uint32_t ibytes = static_cast<uint32_t>(cpu.indices.size() * sizeof(uint32_t));
    out.vb = device_.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, vbytes, name);
    out.ib = device_.create_buffer(SDL_GPU_BUFFERUSAGE_INDEX, ibytes, name);
    if (!out.vb || !out.ib || !device_.upload_buffer(out.vb, cpu.vertices.data(), vbytes) ||
        !device_.upload_buffer(out.ib, cpu.indices.data(), ibytes)) {
        return false;
    }
    out.index_count = static_cast<uint32_t>(cpu.indices.size());
    if (cpu.pose_rows > 0u && cpu.pose_width > 0u) {
        Gpu3DTextureDesc td{};
        td.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
        td.width = cpu.pose_width;
        td.height = cpu.pose_rows;
        td.name = name;
        out.pose = device_.create_texture(td);
        if (!out.pose ||
            !device_.upload_texture(out.pose, 0u, cpu.pose_rgba32f.data(), cpu.pose_rgba32f.size() * sizeof(float))) {
            out.pose.reset();
            out.pose_rows = 0u;
        } else {
            out.pose_rows = cpu.pose_rows;
        }
    }
    if (textures != nullptr && textures->valid()) {
        Gpu3DTextureDesc ad{};
        ad.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
        ad.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
        ad.width = textures->width;
        ad.height = textures->height;
        ad.layers = textures->layers;
        ad.name = name;
        out.albedo = device_.create_texture(ad);
        if (out.albedo) {
            const size_t layer_bytes = static_cast<size_t>(textures->width) * textures->height * 4u;
            bool tex_ok = true;
            for (uint32_t l = 0u; l < textures->layers; ++l) {
                if (!device_.upload_texture(out.albedo, l, textures->rgba.data() + static_cast<size_t>(l) * layer_bytes,
                                            layer_bytes)) {
                    tex_ok = false;
                    break;
                }
            }
            if (!tex_ok) out.albedo.reset();
            else ++stats_.textured_meshes;
        }
    }
    out.clips = cpu.clips;
    out.bbox_min = cpu.bbox_min;
    out.bbox_max = cpu.bbox_max;
    ++stats_.mesh_uploads;
    return true;
}

Gpu3DWorldRenderer::MeshGpu* Gpu3DWorldRenderer::ant_mesh(uint32_t ant_class) {
    const uint32_t cls = ant_class % kGpuWorldAntClasses;
    if (impl_->ants[cls]) return impl_->ants[cls].get();
    if (impl_->ant_tried[cls]) return nullptr;
    impl_->ant_tried[cls] = true;
    auto mesh = std::make_unique<MeshGpu>();
    mesh->layer = Gpu3DModelLayer::Unit;
    Gpu3DMeshCpu cpu;
    Gpu3DTextureArrayCpu tex_arr;
    bool ok = false;
    if (impl_->packs) {
        // Prefer LOD0 for crisp Hyperrealism close-up detail (Stocky Combat Ant collar, Swimmer snorkel/tank/flippers).
        for (const char* lod : {"lod0", "lod1"}) {
            const std::string entry = std::string("ant_") + kAntClassNames[cls] + "_" + lod + ".glb";
            const uint8_t* ptr = nullptr;
            size_t sz = 0u;
            if (impl_->bundle.ants_pack().read_entry(entry, ptr, sz) &&
                impl_->bake(ptr, sz, true, 30.0f, cpu, tex_arr)) {
                ok = true;
                break;
            }
        }
    }
    mesh->glb = ok;
    if (!ok) {
        cpu = make_procedural_ant_mesh(cls);
        tex_arr = Gpu3DTextureArrayCpu{};
    }
    if (!upload_mesh(cpu, tex_arr.valid() ? &tex_arr : nullptr, *mesh, "gpu3d_world_ant")) return nullptr;
    impl_->ants[cls] = std::move(mesh);
    return impl_->ants[cls].get();
}

Gpu3DWorldRenderer::MeshGpu* Gpu3DWorldRenderer::item_mesh_by_index(int32_t item_idx) {
    if (!impl_->packs || item_idx < 0 || static_cast<size_t>(item_idx) >= impl_->bundle.item_metrics().size()) {
        return nullptr;
    }
    auto it = impl_->items.find(item_idx);
    if (it != impl_->items.end()) return it->second.get();
    if (impl_->failed_items.count(item_idx) != 0u) return nullptr;
    const ItemMetric& m = impl_->bundle.item_metrics()[static_cast<size_t>(item_idx)];
    const std::string entry = m.id + ".glb";
    const uint8_t* ptr = nullptr;
    size_t sz = 0u;
    Gpu3DMeshCpu cpu;
    Gpu3DTextureArrayCpu tex_arr;
    auto mesh = std::make_unique<MeshGpu>();
    if (!impl_->bundle.items_pack().read_entry(entry, ptr, sz) ||
        !impl_->bake(ptr, sz, false, 24.0f, cpu, tex_arr) ||
        !upload_mesh(cpu, tex_arr.valid() ? &tex_arr : nullptr, *mesh, "gpu3d_world_item")) {
        impl_->failed_items.insert(item_idx);
        return nullptr;
    }
    mesh->glb = true;
    bool is_hill = false;
    for (int32_t id : kHillChdId) {
        if (m.chd_id == id) is_hill = true;
    }
    bool is_pu = false;
    for (int i = 1; i <= 5; ++i) {
        if (m.chd_id == kPowerupChdId[i]) is_pu = true;
    }
    mesh->overhead = !is_hill && !is_pu && gpu_is_overhead_prop(m);
    mesh->layer = is_pu ? Gpu3DModelLayer::PowerUp : (mesh->overhead ? Gpu3DModelLayer::Overhead : Gpu3DModelLayer::Ground);
    MeshGpu* raw = mesh.get();
    impl_->items.emplace(item_idx, std::move(mesh));
    return raw;
}

Gpu3DWorldRenderer::MeshGpu* Gpu3DWorldRenderer::shape_mesh(Gpu3DItemShape shape) {
    const size_t i = static_cast<size_t>(shape);
    if (i >= impl_->shapes.size()) return nullptr;
    if (!impl_->shapes[i]) {
        auto mesh = std::make_unique<MeshGpu>();
        mesh->overhead = (shape == Gpu3DItemShape::Plant);
        mesh->layer = (shape == Gpu3DItemShape::PowerUp)
                          ? Gpu3DModelLayer::PowerUp
                          : (mesh->overhead ? Gpu3DModelLayer::Overhead : Gpu3DModelLayer::Ground);
        if (!upload_mesh(make_procedural_item_mesh(shape), nullptr, *mesh, "gpu3d_world_shape")) return nullptr;
        impl_->shapes[i] = std::move(mesh);
    }
    return impl_->shapes[i].get();
}

bool Gpu3DWorldRenderer::ensure_terrain(const ants::sim::Grid& grid) {
    bool rebuild = terrain_dirty_ || !height_tex_ || !material_tex_ || heightfield_.width != grid.width() ||
                   heightfield_.height != grid.height() || heightfield_.canyon != grid.canyon();
    if (!rebuild && ++frames_since_signature_ >= kSignatureRecheckFrames) {
        frames_since_signature_ = 0u;
        rebuild = terrain_signature(grid) != heightfield_.signature;
    }
    if (!rebuild) return true;
    terrain_dirty_ = false;
    frames_since_signature_ = 0u;
    build_heightfield(grid, heightfield_);
    if (heightfield_.width == 0u || heightfield_.height == 0u) return false;
    if (!height_tex_ || height_tex_.width() != heightfield_.width || height_tex_.height() != heightfield_.height) {
        Gpu3DTextureDesc td{};
        td.format = SDL_GPU_TEXTUREFORMAT_R16_UNORM;
        td.width = heightfield_.width;
        td.height = heightfield_.height;
        td.name = "gpu3d_world_height";
        height_tex_ = device_.create_texture(td);
        if (!height_tex_) {
            last_error_ = "height texture: " + device_.last_error();
            return false;
        }
    }
    if (!material_tex_ || material_tex_.width() != heightfield_.width || material_tex_.height() != heightfield_.height) {
        Gpu3DTextureDesc md{};
        md.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        md.width = heightfield_.width;
        md.height = heightfield_.height;
        md.name = "gpu3d_world_material";
        material_tex_ = device_.create_texture(md);
        if (!material_tex_) {
            last_error_ = "material texture: " + device_.last_error();
            return false;
        }
    }
    if (!device_.upload_texture(height_tex_, 0u, heightfield_.texels.data(),
                                heightfield_.texels.size() * sizeof(uint16_t)) ||
        !device_.upload_texture(material_tex_, 0u, heightfield_.material_rgba.data(),
                                heightfield_.material_rgba.size())) {
        last_error_ = "terrain upload: " + device_.last_error();
        return false;
    }
    ++stats_.terrain_uploads;
    return true;
}

bool Gpu3DWorldRenderer::build_frame(const ants::sim::WorldState& world, const ants::sim::Grid& grid,
                                     const SceneList& scene, const ants::assets::AssetArchive* archive,
                                     const Gpu3DWorldView& view, int32_t target_w, int32_t target_h) {
    (void)world;
    const uint32_t terrain_uploads = stats_.terrain_uploads;
    const uint32_t mesh_uploads = stats_.mesh_uploads;
    const uint32_t textured_meshes = stats_.textured_meshes;
    stats_ = Gpu3DWorldStats{};
    stats_.terrain_uploads = terrain_uploads;
    stats_.mesh_uploads = mesh_uploads;
    stats_.textured_meshes = textured_meshes;
    stats_.glb_models = using_model_packs();
    if (!initialized_) {
        last_error_ = "Gpu3DWorldRenderer is not initialised";
        return false;
    }
    if (!ensure_terrain(grid)) return false;
    decks_ = grid.canyon() ? grid.platforms() : std::array<ants::sim::MovingPlatform, 3>{};
    if (grid.canyon()) motion_.update(decks_, view.time_sec);
    else motion_ = {};
    const bool flyover = view.flyover.active;
    placement_ = flyover ? compute_world_placement(view.canvas_w, view.canvas_h, target_w, target_h, view.picture, 0, 0,
                                                   view.picture.w, view.picture.h)
                         : compute_world_placement(view.canvas_w, view.canvas_h, target_w, target_h, view.picture,
                                                   view.view_x, view.view_y, view.viewport_w, view.viewport_h);
    if (!placement_.valid) {
        last_error_ = "empty 3D viewport";
        return false;
    }
    const float lift = heightfield_.lift;
    const float map_w = static_cast<float>(std::max<uint32_t>(1u, grid.width()));
    const float map_h = static_cast<float>(std::max<uint32_t>(1u, grid.height()));

    // Camera: the exact gameplay Camera3D (53-degree oblique ortho), or the menu fly-over perspective.
    Gpu3DFrame& f = frame_;
    float cx = map_w * 0.5f;
    float cz = map_h * 0.5f;
    float radius = 24.0f;
    if (flyover) {
        const float aspect = static_cast<float>(placement_.overlay_viewport.w) /
                             static_cast<float>(std::max(1, placement_.overlay_viewport.h));
        const FlyoverFrame3D fly = build_flyover_frame(view.flyover, aspect);
        f.view_proj = mat4_mul(placement_.crop, mat4_mul(gl_clip_to_gpu_clip(fly.view_proj), translate_y(-lift)));
        f.eye = Vec3f{view.flyover.eye[0], view.flyover.eye[1] + lift, view.flyover.eye[2]};
        f.cam_right = Vec3f{fly.cam_right[0], fly.cam_right[1], fly.cam_right[2]};
        f.cam_up = Vec3f{fly.cam_up[0], fly.cam_up[1], fly.cam_up[2]};
        cx = view.flyover.target[0];
        cz = view.flyover.target[2];
        radius = 22.0f;
        overlay_ = OverlayProjection{};
    } else {
        const Camera3D cam = Camera3D::from_2d(static_cast<double>(view.cam_x_px), static_cast<double>(view.cam_y_px),
                                               view.zoom,
                                               LayoutRect{view.view_x, view.view_y, view.viewport_w, view.viewport_h}, view.tilt);
        f.view_proj = mat4_mul(placement_.crop, mat4_mul(gl_clip_to_gpu_clip(cam.vp_world), translate_y(-lift)));
        cx = static_cast<float>(cam.center_x_tiles);
        cz = static_cast<float>(cam.center_z_tiles);
        f.eye = Vec3f{cx, 40.0f * cam.pitch.sine + lift, cz + 40.0f * cam.pitch.cosine};
        f.cam_right = Vec3f{1.0f, 0.0f, 0.0f};
        f.cam_up = Vec3f{0.0f, cam.pitch.cosine, -cam.pitch.sine};
        const float hw = static_cast<float>(cam.half_w_tiles);
        const float hh = static_cast<float>(cam.half_h_tiles) + 6.0f * std::max(0.0f, cam.lift() - kLift);
        radius = std::sqrt(hw * hw + hh * hh) + 2.0f;
        overlay_ = OverlayProjection{cam, placement_.overlay_viewport, placement_.canvas_per_pixel_x,
                                     placement_.canvas_per_pixel_y};
    }
    f.time_sec = view.time_sec;
    f.light = Gpu3DLighting{};
    if (heightfield_.canyon) {
        f.light.dir_to_light = Vec3f{-0.42f, 0.80f, 0.42f};
        f.light.key_color = Vec3f{1.65f, 1.46f, 1.24f};
        f.light.sky_color = Vec3f{0.34f, 0.42f, 0.56f};
        f.light.ground_color = Vec3f{0.20f, 0.13f, 0.08f};
        f.light.clear_color = Vec3f{0.085f, 0.055f, 0.040f};
        f.light.fog_color = Vec3f{0.72f, 0.58f, 0.46f};
    } else {
        f.light.dir_to_light = Vec3f{-0.42f, 0.79f, 0.48f};
        f.light.key_color = Vec3f{1.58f, 1.48f, 1.32f};
        f.light.sky_color = Vec3f{0.32f, 0.40f, 0.52f};
        f.light.ground_color = Vec3f{0.13f, 0.12f, 0.08f};
        f.light.clear_color = Vec3f{0.048f, 0.068f, 0.032f};
        f.light.fog_color = Vec3f{0.62f, 0.72f, 0.82f};
    }
    f.light.shadow_strength = 0.82f;
    f.light.exposure = 1.0f;
    f.light.fog_density = flyover ? 0.012f : 0.0f;
    f.shadows = view.shadows;
    f.shadow_center = Vec3f{cx, lift + (heightfield_.canyon ? 1.8f : 0.0f), cz};
    f.shadow_radius = std::max(radius, 6.0f);
    f.render_scale = std::clamp(view.render_scale, 0.5f, 1.0f);
    f.sharpness = 0.25f;
    f.terrain.volcano = grid.volcano();
    f.terrain.photos = photos_.garden ? &photos_ : nullptr;
    f.terrain.height_tex = &height_tex_;
    f.terrain.material_tex = &material_tex_;
    f.terrain.albedo_array = &terrain_albedo_;
    f.terrain.height_scale = heightfield_.height_scale;
    f.terrain.grid_cells = std::clamp<uint32_t>(6u * std::max(grid.width(), grid.height()), grid.volcano() ? 448u : 256u, 512u);
    f.terrain.map_w_tiles = map_w;
    f.terrain.map_h_tiles = map_h;
    f.terrain.water_level = heightfield_.water_level;
    f.terrain.water_surface = heightfield_.water_surface;
    f.terrain.lift = lift;
    f.terrain.surround_margin = kGpuWorldSurroundMargin;
    f.terrain.is_canyon = heightfield_.canyon;
    f.terrain.hyper_fx = 1.0f;
    f.water.clear();
    if (!heightfield_.canyon && !heightfield_.water.empty()) {
        // Single map-spanning water surface sheet clipped smoothly in ps_water to the rounded domain-warped
        // shoreline mask (zero blocky 90-degree tile seams and zero double-blend strip boundaries).
        Gpu3DWaterRect sheet{};
        sheet.rect[0] = 0.0f;
        sheet.rect[1] = 0.0f;
        sheet.rect[2] = map_w;
        sheet.rect[3] = map_h;
        sheet.params[0] = heightfield_.water_surface;
        sheet.params[1] = 0.015f;
        sheet.params[2] = 0.18f;
        sheet.params[3] = 0.0f;
        f.water.push_back(sheet);
    }
    f.billboards.clear();
    f.discs.clear();
    f.beams.clear();

    impl_->reset_frame();
    ant_anchors_.clear();
    const float t = view.time_sec;
    const auto ground = [&](float x, float z) {
        return heightfield_.canyon ? (lift + sample_sim_elevation(x, z)) : heightfield_.sample(x, z);
    };
    const auto add_flame = [&](float x, float y, float z, float half, float seed) {
        f.billboards.push_back(Gpu3DBillboard{{x, y, z, half}, {1.6f, 0.75f, 0.22f, 1.0f},
                                              {std::fmod(t * 1.7f + seed, 1.0f), 1.0f, seed * 6.28f, seed}});
    };
    const auto add_smoke = [&](float x, float y, float z, float half, float age, float seed) {
        f.billboards.push_back(Gpu3DBillboard{{x, y, z, half}, {0.32f, 0.30f, 0.28f, 0.70f},
                                              {std::clamp(age, 0.0f, 1.0f), 0.0f, seed * 6.28f, seed}});
    };
    const auto add_disc = [&](float x, float y, float z, float r, Vec4f col, float thickness, float spin, float kind,
                              float dashes) {
        f.discs.push_back(Gpu3DDisc{{x, y, z, r}, {col.x, col.y, col.z, col.w}, {thickness, spin, kind, dashes}});
    };

    if (grid.volcano()) {
        const auto& hazards = grid.hazards();
        for (size_t j = 0; j < hazards.vent_count(); ++j) {
            const auto& s = hazards.vent(j);
            const auto cone = hazards.vent_layout(j).cone;
            const float vx = static_cast<float>(cone.x) + 1.0f;
            const float vz = static_cast<float>(cone.y) + 1.0f;
            const float x = static_cast<float>(s.target.x) + 0.5f;
            const float z = static_cast<float>(s.target.y) + 0.5f;
            const float y = lift + kGpuWorldCanyonRim;
            const float p = static_cast<float>(s.phase_tick) / static_cast<float>(std::max(1, s.phase_length));
            const float pulse = 0.5f + 0.5f * std::sin(12.0f * t);
            add_smoke(vx, y + 2.0f + pulse, vz, 0.64f, std::fmod(t * 0.6f, 1.0f), vx);
            if (s.phase == sim::HazardPhase::Warning || s.phase == sim::HazardPhase::Erupting) {
                add_disc(x, y, z, 1.55f, {4.0f, 0.36f, 0.02f, 0.68f + 0.32f * pulse}, 0.10f, t, 0.0f, 12.0f);
                add_disc(x, y, z, 1.42f, {3.0f, 0.12f, 0.01f, 0.6f}, 0.05f, t, 0.0f, 0.0f);
                add_flame(vx, y + 1.9f, vz, 0.42f + pulse * 0.22f, vz);
            }
            if (s.phase == sim::HazardPhase::Erupting) {
                for (int k = 0; k < 9; ++k) {
                    const float a = std::max(0.0f, p - 0.025f * static_cast<float>(k));
                    add_flame(vx + (x - vx) * a, y + (1.0f - a) * (1.8f + 12.0f * a),
                              vz + (z - vz) * a, 0.36f - 0.028f * static_cast<float>(k), a);
                }
            }
            if (s.phase == sim::HazardPhase::ActiveLava || s.phase == sim::HazardPhase::Cooling) {
                const float heat = s.phase == sim::HazardPhase::Cooling ? 1.0f - p : 1.0f;
                add_disc(x, y, z, 1.54f, {1.0f, 0.3f, 0.02f, heat}, heat, t, 2.0f, 0.0f);
            }
        }
    }

    // Places one item instance. GLB items use the pack metrics (offset, scale, feet on the ground) like
    // ItemsRenderer3D; procedural shapes sit centred on the anchor tile.
    const auto emit_item = [&](int32_t item_idx, Gpu3DItemShape shape, float col_f, float row_f, float yaw,
                               float y_lift, float scale_mul, float clip_time, uint8_t team, bool force_deck_y = false) {
        MeshGpu* mesh = item_mesh_by_index(item_idx);
        float wx = 0.0f;
        float wz = 0.0f;
        float sc = scale_mul;
        if (mesh != nullptr) {
            const ItemMetric& m = impl_->bundle.item_metrics()[static_cast<size_t>(item_idx)];
            wx = col_f + m.ox;
            wz = row_f + m.oz;
            sc = m.scale * scale_mul;
        } else {
            mesh = shape_mesh(shape);
            if (mesh == nullptr) return;
            wx = col_f + 0.5f;
            wz = row_f + 0.5f;
        }
        Gpu3DModelInstance inst{};
        const float base_y = force_deck_y ? (lift + kGpuWorldCanyonRim) : ground(wx, wz);
        const float wy = -mesh->bbox_min[1] * sc + y_lift + base_y;
        float row_f_anim = 0.0f;
        float row_cap = 0.0f;
        if (mesh->pose_rows > 0u && !mesh->clips.empty()) {
            const Gpu3DClip* clip = mesh->find_clip("idle");
            if (clip == nullptr) clip = &mesh->clips[0];
            row_f_anim = clip_pose_row(*clip, clip_time, true);
            row_cap = static_cast<float>(clip->start_row + clip->frame_count - 1u);
        }
        inst.pos_yaw[0] = wx;
        inst.pos_yaw[1] = wy;
        inst.pos_yaw[2] = wz;
        inst.pos_yaw[3] = yaw;
        inst.anim_scale[0] = row_f_anim;
        inst.anim_scale[1] = row_cap;
        inst.anim_scale[2] = sc;
        inst.team_meta[0] = static_cast<float>(team & 3u);
        inst.team_meta[3] = team_overrides_[team & 3u].has_value() ? 1.0f : 0.0f;
        inst.team_meta[1] = 1.0f;
        impl_->push(mesh, inst);
        ++stats_.item_instances;
        if (mesh->layer == Gpu3DModelLayer::Overhead) ++stats_.overhead_instances;
    };

    // 0. Grand Canyon 4x3 moving platforms & stone dock piers (#379 / #400 parity).
    if (heightfield_.canyon) {
        if (!impl_->canyon_piers) {
            auto piers = std::make_unique<MeshGpu>();
            piers->layer = Gpu3DModelLayer::Ground;
            if (upload_mesh(make_canyon_piers_mesh(), nullptr, *piers, "gpu3d_canyon_piers")) {
                impl_->canyon_piers = std::move(piers);
            }
        }
        if (!impl_->canyon_deck) {
            auto deck = std::make_unique<MeshGpu>();
            deck->layer = Gpu3DModelLayer::Ground;
            if (upload_mesh(make_canyon_deck_mesh(), nullptr, *deck, "gpu3d_canyon_deck")) {
                impl_->canyon_deck = std::move(deck);
            }
        }
        if (impl_->canyon_piers) {
            Gpu3DModelInstance pi{};
            pi.pos_yaw[1] = lift + kGpuWorldCanyonRim;
            pi.anim_scale[2] = 1.0f;
            pi.team_meta[1] = 0.0f;
            impl_->push(impl_->canyon_piers.get(), pi);
        }
        if (impl_->canyon_deck) {
            for (const ants::sim::MovingPlatform& deck : decks_) {
                Gpu3DModelInstance di{};
                di.pos_yaw[0] = motion_.x[static_cast<size_t>(&deck - decks_.data())];
                di.pos_yaw[1] = lift + kGpuWorldCanyonRim;
                di.pos_yaw[2] = static_cast<float>(deck.row);
                di.anim_scale[2] = 1.0f;
                di.team_meta[1] = 0.0f;
                impl_->push(impl_->canyon_deck.get(), di);
                ++stats_.canyon_decks;
            }
        }
    }

    // 1. Structures: static decor, food, anthills, bridges, fire walls, bombs, lunchboxes, power-ups.
    for (const SceneStructure& s : scene.structures) {
        const int32_t ac = s.anchor_col;
        const int32_t ar = s.anchor_row;
        const float ac_f = static_cast<float>(ac);
        const float ar_f = static_cast<float>(ar);
        const float phase = hash01(static_cast<uint32_t>(ac * 73856093) ^ static_cast<uint32_t>(ar * 19349663)) * 3.0f;
        const float fx = ac_f + 0.5f;
        const float fz = ar_f + 0.5f;
        switch (s.kind) {
            case SceneStructureKind::StaticObject:
            case SceneStructureKind::Food: {
                if (!impl_->emitted.insert(cell_key(ac, ar)).second) break;
                int32_t idx = impl_->resolve_item(s.anim_id, archive);
                if (idx < 0 && s.tile_id != 0x7FFEu && impl_->packs) {
                    idx = impl_->bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id));
                }
                const bool riding_deck = on_deck(ac_f, ar_f) != nullptr;
                const float dx = riding_deck ? deck_offset(ac_f, ar_f) : 0.0f;
                emit_item(idx, s.kind == SceneStructureKind::Food ? Gpu3DItemShape::Food : Gpu3DItemShape::Rock,
                          ac_f + dx, ar_f, 0.0f, 0.0f, 1.0f, t + phase, 0u, riding_deck);
                break;
            }
            case SceneStructureKind::Anthill: {
                if (!impl_->emitted.insert(cell_key(ac, ar)).second) break;
                const uint8_t team = static_cast<uint8_t>(s.team_or_kind & 3u);
                const int32_t idx = impl_->packs ? impl_->bundle.find_item_index_by_chd_id(kHillChdId[team]) : -1;
                emit_item(idx, Gpu3DItemShape::Anthill, ac_f, ar_f, 0.0f, 0.0f, 1.0f, t + static_cast<float>(team) * 0.4f, team);
                break;
            }
            case SceneStructureKind::Bridge: {
                const int32_t idx = impl_->packs ? impl_->bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id)) : -1;
                emit_item(idx, Gpu3DItemShape::Bridge, ac_f, ar_f, 0.0f, heightfield_.lift - ground(fx, fz) + 0.012f, 1.0f, 0.0f, 0u);
                break;
            }
            case SceneStructureKind::FireWall: {
                const int32_t idx = impl_->packs ? impl_->bundle.find_item_index_by_chd_id(kFirewallChdId) : -1;
                emit_item(idx, Gpu3DItemShape::FireBed, ac_f, ar_f, 0.0f, 0.0f, 1.0f, t + phase, 0u);
                const float gy = ground(fx, fz);
                for (int k = 0; k < 3; ++k) {
                    const float seed = hash01(static_cast<uint32_t>(ac * 131 + ar * 977 + k * 7919));
                    add_flame(fx + (seed - 0.5f) * 0.4f, gy + 0.22f + 0.10f * static_cast<float>(k), fz + (0.5f - seed) * 0.3f,
                              0.26f - 0.04f * static_cast<float>(k), seed);
                }
                add_smoke(fx, gy + 0.85f, fz, 0.32f, std::fmod(t * 0.35f + phase, 1.0f), phase);
                break;
            }
            case SceneStructureKind::Bomb: {
                const uint8_t team = static_cast<uint8_t>(s.tile_id >= ants::sim::BOMB_BLACK
                                                              ? ((static_cast<uint32_t>(s.tile_id) - ants::sim::BOMB_BLACK) & 3u)
                                                              : (s.team_or_kind & 3u));
                const int32_t idx = impl_->packs ? impl_->bundle.find_item_index_by_chd_id(kBombChdId[team]) : -1;
                emit_item(idx, Gpu3DItemShape::Bomb, ac_f, ar_f, 0.0f, 0.0f, 1.24f, t + phase, team);
                f.billboards.push_back(Gpu3DBillboard{{fx + 0.05f, ground(fx, fz) + 0.55f, fz, 0.10f},
                                                      {2.2f, 1.6f, 0.6f, 1.0f},
                                                      {std::fmod(t * 3.0f + phase, 1.0f), 2.0f, t * 4.0f, phase}});
                break;
            }
            case SceneStructureKind::Lunchbox: {
                const int32_t idx = impl_->packs ? impl_->bundle.find_item_index_by_chd_id(kLunchboxChdId) : -1;
                const bool riding_deck = on_deck(ac_f, ar_f) != nullptr;
                const float dx = riding_deck ? deck_offset(ac_f, ar_f) : 0.0f;
                const float sc = riding_deck ? 1.65f : (idx >= 0 ? 1.0f : 0.7f);
                emit_item(idx, Gpu3DItemShape::Food, ac_f + dx, ar_f, 0.0f, 0.0f, sc, 0.0f, 0u, riding_deck);
                break;
            }
            case SceneStructureKind::PowerUp: {
                int32_t idx = -1;
                if (impl_->packs) {
                    idx = (s.team_or_kind >= 1u && s.team_or_kind <= 5u)
                              ? impl_->bundle.find_item_index_by_chd_id(kPowerupChdId[s.team_or_kind])
                              : impl_->resolve_item(s.anim_id, archive);
                }
                const float hover = 0.11f + 0.055f * std::sin(t * 2.8f + phase);
                emit_item(idx, Gpu3DItemShape::PowerUp, ac_f, ar_f, t * 1.15f + phase, hover, 1.0f, t + phase, 0u);
                add_disc(fx, ground(fx, fz) + 0.02f, fz, 0.55f, Vec4f{0.45f, 0.85f, 1.2f, 0.55f}, 0.0f, 0.0f, 1.0f, 0.0f);
                break;
            }
        }
    }

    // 2. Plants / flowers (Block-1 object list sprites -> Overhead canopy layer when tall/foliage).
    for (const ScenePlant& p : scene.plants) {
        if (!impl_->emitted.insert(cell_key(p.col, p.row) ^ 0x8000000000000000ull).second) continue;
        const int32_t idx = impl_->resolve_item(p.anim_id, archive);
        const float phase = hash01(static_cast<uint32_t>(p.col) * 2654435761u + static_cast<uint32_t>(p.row)) * 2.0f;
        emit_item(idx, Gpu3DItemShape::Plant, static_cast<float>(p.col), static_cast<float>(p.row), phase * 3.0f, 0.0f,
                  idx >= 0 ? 1.0f : 0.9f, t + phase, 0u);
    }

    // 2b. Organic backyard / canyon outer surround framing props (#401 parity) seated flush on gpu_surround_berm.
    impl_->ensure_surround_ids();
    {
        const int32_t mw = static_cast<int32_t>(grid.width());
        const int32_t mh = static_cast<int32_t>(grid.height());
        constexpr int32_t kBand = 9;
        for (int32_t rz = -kBand; rz < mh + kBand; ++rz) {
            for (int32_t rx = -kBand; rx < mw + kBand; ++rx) {
                if (rx >= 0 && rx < mw && rz >= 0 && rz < mh) continue;
                const uint32_t seed = static_cast<uint32_t>(rx + 256) * 73856093u ^
                                      static_cast<uint32_t>(rz + 256) * 19349663u;
                const float r0 = hash01(seed);
                // Two irregular closed ranks, including the quarter circles outside each corner.
                const float dist = std::hypot(static_cast<float>(std::max({-rx, rx - mw + 1, 0})),
                                              static_cast<float>(std::max({-rz, rz - mh + 1, 0})));
                const bool hedge = !grid.volcano() && (std::abs(dist - 5.0f) < 0.56f || std::abs(dist - 7.0f) < 0.56f);
                if (!hedge && r0 > (grid.volcano() ? 0.12f : 0.35f)) continue;
                const float wx = static_cast<float>(rx) + 0.10f + hash01(seed + 1u) * 0.8f;
                const float wz = static_cast<float>(rz) + 0.10f + hash01(seed + 2u) * 0.8f;
                const float base_render = heightfield_.sample(wx, wz);
                const float base_game = base_render - lift;
                if (heightfield_.canyon && base_game < 2.0f) continue;  // keep canyon gorge ends clear
                const float wy_surf = base_render + gpu_surround_berm(wx, wz, map_w, map_h, heightfield_.canyon, base_game);
                int32_t pidx = -1;
                Gpu3DItemShape fallback = Gpu3DItemShape::Plant;
                if (hedge) {
                    fallback = Gpu3DItemShape::Hedge;
                } else if (grid.volcano() || r0 < 0.11f) {
                    fallback = Gpu3DItemShape::Rock;
                    if (!impl_->surround_rock_ids.empty()) {
                        pidx = impl_->surround_rock_ids[seed % impl_->surround_rock_ids.size()];
                    }
                } else if (r0 < 0.22f && !impl_->surround_grass_ids.empty()) {
                    pidx = impl_->surround_grass_ids[seed % impl_->surround_grass_ids.size()];
                } else if (!impl_->surround_flower_ids.empty()) {
                    pidx = impl_->surround_flower_ids[seed % impl_->surround_flower_ids.size()];
                }
                MeshGpu* mesh = item_mesh_by_index(pidx);
                float sc = hedge ? 0.77f + 0.66f * r0 + 0.34f * (dist - 5.0f) : 0.48f + hash01(seed + 3u) * 0.66f;
                if (mesh != nullptr) {
                    sc *= impl_->bundle.item_metrics()[static_cast<size_t>(pidx)].scale;
                } else {
                    mesh = shape_mesh(fallback);
                    if (mesh == nullptr) continue;
                }
                Gpu3DModelInstance inst{};
                inst.pos_yaw[0] = wx;
                inst.pos_yaw[1] = wy_surf - mesh->bbox_min[1] * sc - 0.04f;
                inst.pos_yaw[2] = wz;
                inst.pos_yaw[3] = hash01(seed + 4u) * 6.2831853f;
                inst.anim_scale[2] = sc;
                inst.team_meta[1] = 0.0f;
                inst.team_meta[2] = hedge ? -1.0f : (grid.volcano() ? -2.0f : 0.0f);
                impl_->push(mesh, inst);
                ++stats_.surround_instances;
            }
        }
    }

    // 3. Ants: exact team color, facing yaw, ground / moving-deck / #406 Swimmer underwater height and pose rows.
    for (const SceneAnt& a : scene.ants) {
        const uint32_t cls = std::min<uint32_t>(static_cast<uint32_t>(a.type), kGpuWorldAntClasses - 1u);
        MeshGpu* mesh = ant_mesh(cls);
        if (mesh == nullptr) continue;
        float x = static_cast<float>(a.draw_x) / kTile;
        const float z = static_cast<float>(a.draw_y) / kTile;
        const bool riding_deck = on_deck(x, z) != nullptr;
        if (riding_deck) x += deck_offset(x, z);
        const bool wet = !heightfield_.canyon &&
                         (a.is_swimming || a.state == ants::sim::UnitState::Swimming || a.is_drowning);
        bool loops = true;
        const char* key = ant_clip_key(a, loops);
        const float ant_scale = mesh->glb ? kGpuWorldGlbAntScale * kAntClassScaleMul[cls] : 1.0f;
        float gy = 0.0f;
        if (wet) {
            float depth_frac = kGpuWorldSwimmerSwimDepthFrac;
            if (std::strcmp(key, "idlewater") == 0) {
                const float bob = 0.025f * std::sin(t * 2.4f + static_cast<float>(a.id));
                depth_frac = kGpuWorldSwimmerHoverDepthFrac + bob;
            } else if (a.is_drowning || a.state == ants::sim::UnitState::Drowning) {
                depth_frac = -0.50f;
            }
            gy = -mesh->bbox_min[1] * ant_scale + heightfield_.water_surface + depth_frac * ant_scale;
        } else {
            const float base_y = riding_deck ? (lift + kGpuWorldCanyonRim) : ground(x, z);
            gy = -mesh->bbox_min[1] * ant_scale + base_y;
        }
        float row_f = 0.0f;
        float row_cap = 0.0f;
        if (mesh->pose_rows > 0u) {
            const Gpu3DClip* clip = mesh->find_clip(key);
            if (clip == nullptr) clip = mesh->find_clip("idle");
            if (clip == nullptr && !mesh->clips.empty()) clip = &mesh->clips[0];
            if (clip != nullptr) {
                row_f = clip_pose_row(*clip, static_cast<float>(a.clip_elapsed_ms) * 0.001f, loops);
                row_cap = static_cast<float>(clip->start_row + clip->frame_count - 1u);
            }
        }
        Gpu3DModelInstance inst{};
        inst.pos_yaw[0] = x;
        inst.pos_yaw[1] = gy;
        inst.pos_yaw[2] = z;
        inst.pos_yaw[3] = ant_facing_yaw(a.facing);
        inst.anim_scale[0] = row_f;
        inst.anim_scale[1] = row_cap;
        inst.anim_scale[2] = ant_scale;
        inst.team_meta[0] = static_cast<float>(a.player_id & 3u);
        inst.team_meta[1] = 1.0f;
        inst.team_meta[2] = wet ? 1.0f : 0.0f;
        inst.team_meta[3] = heightfield_.water_surface;
        impl_->push(mesh, inst);
        ++stats_.ant_instances;
        ant_anchors_[a.id] = Vec3f{x, gy - lift + 0.12f, z};
        if (wet) {
            add_disc(x, heightfield_.water_surface + 0.01f, z, 0.30f + 0.06f * std::sin(t * 4.0f + static_cast<float>(a.id)),
                     Vec4f{0.75f, 0.90f, 1.0f, 0.45f}, 0.22f, 0.0f, 0.0f, 0.0f);
        }
        if (a.burn_elapsed_ms >= 0) add_flame(x, gy + 0.25f, z, 0.22f, hash01(a.id));
    }

    // 4. Overlays as ground VFX: selection rings, hill brackets, transient effects.
    for (const SceneSelectionMarker& mk : scene.selection_markers) {
        const float x = static_cast<float>(mk.px) / kTile;
        const float z = static_cast<float>(mk.py) / kTile;
        const Vec4f col = mk.ears_anim_id == 61u   ? Vec4f{1.6f, 0.25f, 0.30f, 0.9f}
                          : mk.ears_anim_id == 60u ? Vec4f{1.6f, 1.0f, 0.25f, 0.9f}
                                                   : Vec4f{0.25f, 1.5f, 0.55f, 0.9f};
        add_disc(x, ground(x, z) + 0.03f, z, 0.42f, col, 0.16f, t * 1.5f, 0.0f, 8.0f);
    }
    if (scene.has_hill_brackets) {
        const float x = static_cast<float>(scene.hill_brackets.px) / kTile;
        const float z = static_cast<float>(scene.hill_brackets.py) / kTile;
        add_disc(x, ground(x, z) + 0.04f, z, 1.6f, Vec4f{1.5f, 1.15f, 0.40f, 0.85f}, 0.08f, t, 0.0f, 12.0f);
    }
    for (const SceneEffect& e : scene.effects) {
        const float x = static_cast<float>(e.px) / kTile;
        const float z = static_cast<float>(e.py) / kTile;
        const float gy = ground(x, z);
        const float age = e.duration_ms > 0u ? static_cast<float>(e.elapsed_ms) / static_cast<float>(e.duration_ms)
                                             : std::fmod(t, 1.0f);
        const float seed = hash01(static_cast<uint32_t>(e.px * 31 + e.py));
        if (contains_ci(e.anim_name, "splash") || contains_ci(e.anim_name, "water")) {
            add_disc(x, heightfield_.water_surface + 0.01f, z, 0.2f + 0.5f * age, Vec4f{0.8f, 0.95f, 1.1f, 0.7f * (1.0f - age)},
                     0.2f, 0.0f, 0.0f, 0.0f);
        } else if (contains_ci(e.anim_name, "fire") || contains_ci(e.anim_name, "flame") || contains_ci(e.anim_name, "burn")) {
            add_flame(x, gy + 0.3f, z, 0.3f, seed);
        } else if (contains_ci(e.anim_name, "expl") || contains_ci(e.anim_name, "boom") || contains_ci(e.anim_name, "bomb")) {
            add_flame(x, gy + 0.35f, z, 0.55f * (1.0f - 0.5f * age), seed);
            add_smoke(x, gy + 0.55f + age * 0.6f, z, 0.45f + 0.4f * age, age, seed);
        } else {
            add_smoke(x, gy + 0.25f + age * 0.4f, z, 0.22f + 0.25f * age, age, seed);
        }
    }
    for (const SceneBurnOverlay& b : scene.burn_overlays) {
        const float x = static_cast<float>(b.px) / kTile;
        const float z = static_cast<float>(b.py) / kTile;
        add_flame(x, ground(x, z) + 0.3f, z, 0.25f, hash01(b.ant_id + 17u));
    }
    for (const SceneTransientSprite& s : scene.transient_sprites) {
        const float x = static_cast<float>(s.px) / kTile;
        const float z = static_cast<float>(s.py) / kTile;
        add_smoke(x, ground(x, z) + 0.3f, z, 0.3f, std::fmod(static_cast<float>(s.elapsed_ms) * 0.001f, 1.0f),
                  hash01(static_cast<uint32_t>(s.px + s.py * 7)));
    }

    stats_.water_rects = static_cast<uint32_t>(f.water.size());
    stats_.billboards = static_cast<uint32_t>(f.billboards.size());
    stats_.discs = static_cast<uint32_t>(f.discs.size());
    return true;
}

bool Gpu3DWorldRenderer::render(const Gpu3DCompositeTarget& target, bool wait) {
    if (!initialized_) {
        last_error_ = "Gpu3DWorldRenderer is not initialised";
        return false;
    }
    Gpu3DContext ctx(device_);
    if (!ctx.begin()) {
        last_error_ = std::string("command buffer: ") + SDL_GetError();
        return false;
    }
    batches_.clear();
    for (MeshGpu* m : impl_->active) {
        if (m->pending.empty()) continue;
        const uint32_t count = static_cast<uint32_t>(m->pending.size());
        if (count > m->inst_cap || !m->inst) {
            uint32_t cap = 16u;
            while (cap < count) cap *= 2u;
            m->inst = device_.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, cap * static_cast<uint32_t>(sizeof(Gpu3DModelInstance)),
                                            "gpu3d_world_instances");
            if (!m->inst) {
                ctx.cancel();
                last_error_ = "instance buffer: " + device_.last_error();
                return false;
            }
            m->inst_cap = cap;
        }
        // Whole-buffer writes cycle the buffer, so the previous frame's instances are never overwritten in flight.
        m->pending.resize(m->inst_cap);
        if (!ctx.upload(m->inst, m->pending.data(), m->inst_cap * static_cast<uint32_t>(sizeof(Gpu3DModelInstance)))) {
            ctx.cancel();
            last_error_ = "instance upload: " + device_.last_error();
            return false;
        }
        Gpu3DModelBatch b{};
        b.vertices = &m->vb;
        b.indices = &m->ib;
        b.index_count = m->index_count;
        b.index32 = true;
        b.instances = &m->inst;
        b.instance_count = count;
        b.pose_tex = m->pose_rows > 0u ? &m->pose : nullptr;
        b.pose_rows = m->pose_rows;
        b.albedo_array = m->albedo ? &m->albedo : nullptr;
        b.casts_shadow = true;
        b.layer = m->layer;
        batches_.push_back(b);
    }
    frame_.models = batches_.empty() ? nullptr : batches_.data();
    frame_.model_count = static_cast<uint32_t>(batches_.size());
    const bool ok = scene_.render(ctx, frame_, target);
    if (!ok) {
        last_error_ = scene_.last_error();
        ctx.cancel();
        return false;
    }
    if (!ctx.submit(wait)) {
        last_error_ = std::string("submit: ") + SDL_GetError();
        return false;
    }
    stats_.model_batches = frame_.model_count;
    stats_.draws = scene_.stats().draws;
    stats_.passes = scene_.stats().passes;
    stats_.render_w = scene_.stats().render_w;
    stats_.render_h = scene_.stats().render_h;
    stats_.upscaled = scene_.stats().upscaled;
    return true;
}

bool Gpu3DWorldRenderer::render_world(const ants::sim::WorldState& world, const ants::sim::Grid& grid,
                                      const SceneList& scene, const ants::assets::AssetArchive* archive,
                                      const Gpu3DWorldView& view, Gpu3DCompositeTarget target) {
    if (target.texture == nullptr || target.tex_w <= 0 || target.tex_h <= 0) {
        last_error_ = "no composite target";
        return false;
    }
    if (!build_frame(world, grid, scene, archive, view, target.tex_w, target.tex_h)) return false;
    target.dst = placement_.dst;
    return render(target, false);
}

}  // namespace ants::app::render3d::gpu
