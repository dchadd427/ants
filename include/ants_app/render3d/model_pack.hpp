#pragma once

// Flat binary ANTS3DPK v1 asset pack loader, manifest_3d.json + item_metrics.json parser,
// self-contained SHA-256 verifier (portable across desktop and WebGL2), and asset directory discovery.
// Pure CPU (no GL or SDL required) so unit tests exercise every validation path under SDL_VIDEO_DRIVER=dummy.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ants::app::render3d {

inline constexpr char kPackMagic[8] = {'A', 'N', 'T', 'S', '3', 'D', 'P', 'K'};
inline constexpr uint32_t kPackVersion = 1u;
inline constexpr size_t kPackHeaderBytes = 16u;
inline constexpr size_t kPackTocPrefixBytes = 52u;
inline constexpr size_t kPackPayloadAlign = 8u;
inline constexpr float kDefaultKLift = 0.7535541f;  // exact cot(53 deg)

/// Computes raw 32-byte SHA-256 digest (RFC 6234) over `data[0..len)`.
std::array<uint8_t, 32> sha256_bytes(const uint8_t* data, size_t len) noexcept;

/// Formats a 32-byte SHA-256 digest as 64 lowercase hexadecimal characters.
std::string sha256_hex(const std::array<uint8_t, 32>& digest);

/// Convenience SHA-256 lowercase hex digest over `data[0..len)`.
std::string sha256_hex(const uint8_t* data, size_t len);

struct PackEntry {
    std::string name;
    uint64_t offset{0};
    uint64_t size{0};
    std::array<uint8_t, 32> sha256{};
};

/// Single flat-binary `ANTS3DPK` v1 archive held in memory with O(log N) binary-search lookup.
class ModelPack {
public:
    ModelPack() = default;

    bool load_from_memory(std::vector<uint8_t> bytes, bool verify_hashes = true, std::string* error_out = nullptr);
    bool load_from_file(const std::string& path, bool verify_hashes = true, std::string* error_out = nullptr);
    void clear() noexcept;

    bool valid() const noexcept { return valid_; }
    size_t entry_count() const noexcept { return entries_.size(); }
    size_t raw_size() const noexcept { return raw_.size(); }
    const std::vector<PackEntry>& entries() const noexcept { return entries_; }

    const PackEntry* find(std::string_view name) const noexcept;
    bool read_entry(std::string_view name, const uint8_t*& data_out, size_t& size_out) const noexcept;
    std::string file_sha256_hex() const;

private:
    bool valid_{false};
    std::vector<uint8_t> raw_;
    std::vector<PackEntry> entries_;
};

/// Placement & 1:1 sprite-footprint metric for a single 3D map item (from `item_metrics.json`).
struct ItemMetric {
    std::string id;         // Case-preserving ID matching `<id>.glb` in items_3d.pack
    std::string key_lower;  // Lowercase lookup key
    int32_t chd_id{-1};     // Original CHD Table-4 animation ID
    std::string category;
    float ox{0.5f};
    float oz{0.5f};
    float scale{1.0f};
    float w_tiles{1.0f};
    float h_tiles{1.0f};
    std::array<float, 3> size{1.0f, 1.0f, 1.0f};
    bool is_plant{false};
    bool is_bridge{false};
};

struct PackManifestEntry {
    std::string file;
    uint32_t entry_count{0};
    uint64_t raw_bytes{0};
    std::string sha256;
};

struct Manifest3D {
    std::string pack_format;
    uint32_t pack_version{0};
    float k_lift{kDefaultKLift};
    int32_t item_count{0};
    int32_t total_ant_clips{0};
    std::unordered_map<std::string, PackManifestEntry> packs;
};

/// Parses `manifest_3d.json` text into `out`. Returns false with error description on schema/parse failure.
bool parse_manifest_3d(std::string_view json_text, Manifest3D& out, std::string* error_out = nullptr);

/// Parses `item_metrics.json` text into `items_out` and `k_lift_out`.
bool parse_item_metrics(std::string_view json_text,
                        std::vector<ItemMetric>& items_out,
                        float& k_lift_out,
                        std::string* error_out = nullptr);

/// Discovers a directory containing `manifest_3d.json` and all 4 `.pack` files.
/// Search order: `override_dir`, `data_root + "assets/models_3d"`, `"assets/models_3d"`,
/// executable folder `assets/models_3d` and `../assets/models_3d`, and user config cache `models_3d/`.
/// `program_dir` overrides `program_folder()` when non-empty (UTF-8, with or without a trailing separator; used by tests).
/// Returns empty string when no complete 3D pack folder is found.
std::string discover_models_3d_dir(const std::string& data_root,
                                   const std::string& override_dir = {},
                                   const std::string& program_dir = {});

/// Complete validated set of all 4 `ANTS3DPK` v1 packs plus parsed manifest & 221 item metrics.
class ModelPackBundle {
public:
    ModelPackBundle() = default;

    bool load_from_dir(const std::string& dir, bool verify_hashes = true, std::string* error_out = nullptr);
    void clear() noexcept;

    bool valid() const noexcept { return valid_; }
    const std::string& directory() const noexcept { return dir_; }
    const Manifest3D& manifest() const noexcept { return manifest_; }
    float k_lift() const noexcept { return k_lift_; }

    const ModelPack& textures_pack() const noexcept { return textures_pack_; }
    const ModelPack& ants_pack() const noexcept { return ants_pack_; }
    const ModelPack& items_pack() const noexcept { return items_pack_; }
    const ModelPack& terrain_pack() const noexcept { return terrain_pack_; }

    const std::vector<ItemMetric>& item_metrics() const noexcept { return item_metrics_; }
    const ItemMetric* find_item_by_chd_id(int32_t chd_id) const noexcept;
    const ItemMetric* find_item_by_name(std::string_view lower_name) const noexcept;
    int32_t find_item_index_by_chd_id(int32_t chd_id) const noexcept;
    int32_t find_item_index_by_name(std::string_view lower_name) const noexcept;

private:
    bool valid_{false};
    std::string dir_;
    Manifest3D manifest_;
    float k_lift_{kDefaultKLift};
    ModelPack textures_pack_;
    ModelPack ants_pack_;
    ModelPack items_pack_;
    ModelPack terrain_pack_;
    std::vector<ItemMetric> item_metrics_;
    std::unordered_map<int32_t, size_t> item_by_chd_id_;
    std::unordered_map<std::string, size_t> item_by_lower_name_;
};

}  // namespace ants::app::render3d
