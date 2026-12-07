// MapSelect3D catalog scanning, live `/maps/all` merging, and HD GPU PNG / procedural fallback preview resolution.
#include "ants_app/map_select_3d.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <unordered_set>

#include "ants_assets/lvl_parser.hpp"
#include "ants_net/netgame.hpp"

namespace fs = std::filesystem;

namespace ants::app::ui_3d {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool ends_with_lvl(std::string_view name) noexcept {
    if (name.size() < 4u) return false;
    const std::string_view tail = name.substr(name.size() - 4u);
    return (tail[0] == '.') &&
           (tail[1] == 'l' || tail[1] == 'L') &&
           (tail[2] == 'v' || tail[2] == 'V') &&
           (tail[3] == 'l' || tail[3] == 'L');
}

std::string strip_lvl_ext(const std::string& filename) {
    if (ends_with_lvl(filename)) return filename.substr(0u, filename.size() - 4u);
    return filename;
}

uint32_t read_le_u32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) | (static_cast<uint32_t>(p[3]) << 24u);
}

uint16_t read_le_u16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8u));
}

bool is_safe_preview_stem(const std::string& stem) noexcept {
    if (stem.empty() || stem.size() > 64u) return false;
    for (const char ch : stem) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

size_t classic_map_rank(const std::string& filename) {
    static constexpr std::array<const char*, 6> kClassicOrder = {{
        "tiny.lvl", "small.lvl", "medium.lvl", "gauntlet.lvl", "treasure.lvl", "islands.lvl"
    }};
    const std::string low = to_lower_ascii(filename);
    for (size_t i = 0u; i < kClassicOrder.size(); ++i) {
        if (low == kClassicOrder[i]) return i;
    }
    return kClassicOrder.size();
}

void sort_catalogs(std::array<std::vector<MapCatalogEntry>, 3>& catalogs) {
    std::stable_sort(catalogs[0].begin(), catalogs[0].end(), [](const MapCatalogEntry& a, const MapCatalogEntry& b) {
        const size_t ra = classic_map_rank(a.filename);
        const size_t rb = classic_map_rank(b.filename);
        if (ra != rb) return ra < rb;
        return to_lower_ascii(a.filename) < to_lower_ascii(b.filename);
    });
    for (size_t c = 1u; c < catalogs.size(); ++c) {
        std::stable_sort(catalogs[c].begin(), catalogs[c].end(), [](const MapCatalogEntry& a, const MapCatalogEntry& b) {
            return to_lower_ascii(a.filename) < to_lower_ascii(b.filename);
        });
    }
}

std::string find_cached_lvl_file(const std::string& cache_dir, const std::string& filename, uint64_t expected_hash) {
    if (cache_dir.empty() || filename.empty()) return {};
    std::error_code ec;
    const fs::path exact = fs::path(cache_dir) / filename;
    if (fs::is_regular_file(exact, ec) && !ec) {
        if (expected_hash == 0u) return exact.string();
        uint64_t h = 0u;
        if (net::hash_file(exact.string(), h) && h == expected_hash) return exact.string();
    }
    return {};
}

}  // namespace

// ============================================================================
// Fast LVL Header Scanner & Catalog Discovery
// ============================================================================

bool MapSelect3D::read_lvl_header_fast(const std::string& path, MapCatalogEntry& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;

    uint8_t head[40]{};
    in.read(reinterpret_cast<char*>(head), 10);
    if (in.gcount() < 10) return false;

    const uint32_t version = read_le_u32(head);
    if (version != assets::LVL_EXPECTED_VERSION && version != assets::LVL_EXTENDED_VERSION) return false;

    const bool extended = (version == assets::LVL_EXTENDED_VERSION);
    out.is_extended = extended;
    out.minutes = read_le_u16(head + 8);

    if (extended) {
        uint8_t ext_hdr[8]{};
        in.read(reinterpret_cast<char*>(ext_hdr), 8);
        if (in.gcount() < 8) return false;
        const uint16_t desc_len = read_le_u16(ext_hdr + 6);
        if (desc_len > assets::LVL_EXTENDED_MAX_DESCRIPTION) return false;
        if (desc_len > 0u) {
            std::string desc(desc_len, '\0');
            if (!in.read(&desc[0], desc_len)) return false;
            const size_t nul = desc.find('\0');
            out.description = (nul == std::string::npos) ? desc : desc.substr(0u, nul);
        }
    } else {
        in.read(reinterpret_cast<char*>(head + 10), 30);
        if (in.gcount() < 30) return false;
        size_t len = 0u;
        while (len < 30u && head[10u + len] != 0u) ++len;
        out.description.assign(reinterpret_cast<const char*>(head + 10u), len);
    }

    uint8_t dict_len_buf[2]{};
    if (!in.read(reinterpret_cast<char*>(dict_len_buf), 2)) return false;
    const uint16_t tile_count = read_le_u16(dict_len_buf);
    if (static_cast<size_t>(tile_count) + 1u > assets::LVL_MAX_DICTIONARY_ENTRIES) return false;

    in.seekg(static_cast<std::streamoff>((static_cast<size_t>(tile_count) + 1u) * 11u), std::ios::cur);
    uint8_t dims[8]{};
    if (!in.read(reinterpret_cast<char*>(dims), 8)) return false;

    const uint32_t rows_raw = read_le_u32(dims);
    const uint32_t cols_raw = read_le_u32(dims + 4);
    out.height = extended ? rows_raw : (rows_raw & 0xFFFFu);
    out.width = extended ? cols_raw : (cols_raw & 0xFFFFu);
    if (out.width == 0u || out.height == 0u) return false;
    if (out.width > 128u || out.height > 128u) out.is_extended = true;
    return true;
}

void MapSelect3D::scan_directory(const std::string& dir, MapCategory default_cat,
                                 std::vector<MapCatalogEntry>& out,
                                 std::vector<MapCatalogEntry>& extended_sink) {
    if (dir.empty()) return;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string name = entry.path().filename().string();
        if (ends_with_lvl(name)) files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
        return to_lower_ascii(a.filename().string()) < to_lower_ascii(b.filename().string());
    });

    for (const fs::path& p : files) {
        MapCatalogEntry item{};
        item.filename = p.filename().string();
        item.full_path = p.string();
        item.display_name = strip_lvl_ext(item.filename);
        item.category = default_cat;
        item.local_present = true;

        std::error_code sz_ec;
        const uintmax_t sz = fs::file_size(p, sz_ec);
        if (!sz_ec) item.file_size = static_cast<uint64_t>(sz);
        (void)net::hash_file(item.full_path, item.hash);

        if (default_cat == MapCategory::Original) {
            assets::LevelData lvl;
            if (lvl.load_from_file(item.full_path, nullptr, assets::LevelLimits::for_play_extended())) {
                item.width = lvl.width();
                item.height = lvl.height();
                item.minutes = lvl.default_minutes;
                item.description = lvl.description;
                item.is_extended = lvl.is_extended() || item.width > 128u || item.height > 128u;
                uint8_t teams_mask = 0u;
                for (const auto& sp : lvl.anthill_spawns) {
                    if (sp.team_id < 4u) teams_mask = static_cast<uint8_t>(teams_mask | (1u << sp.team_id));
                }
                uint8_t cnt = 0u;
                for (int t = 0; t < 4; ++t) cnt += ((teams_mask >> t) & 1u) ? 1u : 0u;
                item.player_count = cnt > 0u ? cnt : uint8_t{4};
            } else if (!read_lvl_header_fast(item.full_path, item)) {
                continue;
            }
        } else {
            if (!read_lvl_header_fast(item.full_path, item)) continue;
        }

        if (default_cat == MapCategory::Extended) {
            item.is_extended = true;
            extended_sink.push_back(item);
        } else {
            out.push_back(item);
            if (item.is_extended) {
                MapCatalogEntry ext_copy = item;
                ext_copy.category = MapCategory::Extended;
                extended_sink.push_back(std::move(ext_copy));
            }
        }
    }
}

void MapSelect3D::scan_cache_directory(const std::string& dir) {
    if (dir.empty()) return;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;

    std::unordered_set<std::string> known;
    for (const auto& cat : catalogs_) {
        for (const auto& e : cat) {
            known.insert(to_lower_ascii(e.filename));
        }
    }

    std::vector<MapCatalogEntry> cached_comm;
    std::vector<MapCatalogEntry> cached_ext;
    scan_directory(dir, MapCategory::Community, cached_comm, cached_ext);

    auto append_unique = [&](std::vector<MapCatalogEntry>& dst, const MapCatalogEntry& e) {
        const std::string low = to_lower_ascii(e.filename);
        for (MapCatalogEntry& cur : dst) {
            if (to_lower_ascii(cur.filename) == low) {
                if (!cur.local_present) {
                    cur.full_path = e.full_path;
                    cur.local_present = true;
                    if (cur.hash == 0u) cur.hash = e.hash;
                    if (cur.file_size == 0u) cur.file_size = e.file_size;
                    if (cur.width == 0u) cur.width = e.width;
                    if (cur.height == 0u) cur.height = e.height;
                    if (cur.minutes == 0u) cur.minutes = e.minutes;
                    if (cur.description.empty()) cur.description = e.description;
                }
                return;
            }
        }
        dst.push_back(e);
    };

    for (const MapCatalogEntry& e : cached_comm) {
        if (known.find(to_lower_ascii(e.filename)) != known.end()) {
            // Upgrade remote-only entry if already listed in any tab.
            for (auto& cat : catalogs_) {
                for (MapCatalogEntry& cur : cat) {
                    if (to_lower_ascii(cur.filename) == to_lower_ascii(e.filename) && !cur.local_present) {
                        cur.full_path = e.full_path;
                        cur.local_present = true;
                        if (cur.hash == 0u) cur.hash = e.hash;
                        if (cur.file_size == 0u) cur.file_size = e.file_size;
                    }
                }
            }
            continue;
        }
        if (is_official_map_filename(e.filename)) continue;
        if (e.is_extended) {
            MapCatalogEntry ext_item = e;
            ext_item.category = MapCategory::Extended;
            append_unique(catalogs_[2], ext_item);
        } else {
            append_unique(catalogs_[1], e);
        }
    }
    sort_catalogs(catalogs_);
}

void MapSelect3D::init(const std::string& maps_dir,
                       const std::string& data_root,
                       const std::string& community_dir_override,
                       const std::string& extended_dir_override) {
    data_root_ = data_root;
    for (auto& cat : catalogs_) cat.clear();
    previews_.clear();

    const std::string comm_dir = !community_dir_override.empty()
        ? community_dir_override
        : (data_root_.empty() ? std::string("Community-Maps") : (data_root_ + "Community-Maps"));
    const std::string ext_dir = !extended_dir_override.empty()
        ? extended_dir_override
        : (data_root_.empty() ? std::string("Extended-Maps") : (data_root_ + "Extended-Maps"));

    scan_directory(maps_dir, MapCategory::Original, catalogs_[0], catalogs_[2]);
    scan_directory(comm_dir, MapCategory::Community, catalogs_[1], catalogs_[2]);
    scan_directory(ext_dir, MapCategory::Extended, catalogs_[2], catalogs_[2]);
    if (!map_cache_dir_.empty()) {
        scan_cache_directory(map_cache_dir_);
    } else {
        sort_catalogs(catalogs_);
    }

    category_ = MapCategory::Original;
    search_query_.clear();
    selected_full_path_.clear();
    selected_filename_lower_.clear();
    rebuild_filter();

    // Default highlight to TREASURE.LVL if present, matching MapSelectScreen.
    if (!select_by_filename(MapSelectScreen::DEFAULT_MAP_FILE) && !filtered_indices_.empty()) {
        selected_filtered_ = 0;
        const MapCatalogEntry& first = catalogs_[0][filtered_indices_[0]];
        selected_full_path_ = first.full_path;
        selected_filename_lower_ = to_lower_ascii(first.filename);
    }

    if (local_chat_.empty()) {
        local_chat_.push_back(RoomChatMessage{"", "Welcome to Match Setup. Choose a map and seats to begin.", 255, true});
    }
}

void MapSelect3D::set_map_cache_dir(std::string dir) {
    map_cache_dir_ = std::move(dir);
    if (!map_cache_dir_.empty()) {
        scan_cache_directory(map_cache_dir_);
        rebuild_filter();
    }
}

void MapSelect3D::merge_remote_catalog(const std::vector<RemoteMapInfo>& remote_maps, const std::string& cache_dir) {
    const std::string effective_cache = !cache_dir.empty() ? cache_dir : map_cache_dir_;
    if (!cache_dir.empty()) map_cache_dir_ = cache_dir;

    if (!effective_cache.empty()) {
        scan_cache_directory(effective_cache);
    }

    for (const RemoteMapInfo& info : remote_maps) {
        if (info.filename.empty()) continue;
        const std::string low = to_lower_ascii(info.filename);

        bool matched_any = false;
        for (auto& cat : catalogs_) {
            for (MapCatalogEntry& cur : cat) {
                if (to_lower_ascii(cur.filename) != low) continue;
                matched_any = true;
                if (info.hash != 0u) cur.hash = info.hash;
                if (info.file_size != 0u) cur.file_size = info.file_size;
                if (!info.thumb_path.empty()) cur.thumb_url = info.thumb_path;
                if (cur.description.empty() && !info.description.empty()) cur.description = info.description;
                if (cur.width == 0u && info.width > 0) cur.width = static_cast<uint32_t>(info.width);
                if (cur.height == 0u && info.height > 0) cur.height = static_cast<uint32_t>(info.height);
                if (cur.minutes == 0u && info.minutes > 0) cur.minutes = static_cast<uint32_t>(info.minutes);
                if (info.players >= 2 && info.players <= 4) cur.player_count = static_cast<uint8_t>(info.players);
                if (!cur.local_present && !effective_cache.empty()) {
                    const std::string cached = find_cached_lvl_file(effective_cache, info.filename, info.hash);
                    if (!cached.empty()) {
                        cur.full_path = cached;
                        cur.local_present = true;
                    }
                }
            }
        }
        if (matched_any) continue;

        const MapCategory target_cat = info.original ? MapCategory::Original
                                     : (info.is_extended ? MapCategory::Extended : MapCategory::Community);

        MapCatalogEntry entry{};
        entry.filename = info.filename;
        entry.display_name = strip_lvl_ext(info.filename);
        entry.description = info.description;
        entry.thumb_url = info.thumb_path;
        entry.hash = info.hash;
        entry.file_size = info.file_size;
        entry.width = info.width > 0 ? static_cast<uint32_t>(info.width) : 0u;
        entry.height = info.height > 0 ? static_cast<uint32_t>(info.height) : 0u;
        entry.minutes = info.minutes > 0 ? static_cast<uint32_t>(info.minutes) : 0u;
        entry.player_count = static_cast<uint8_t>(std::clamp<int32_t>(info.players, 2, 4));
        entry.is_extended = info.is_extended;
        entry.category = target_cat;

        if (!effective_cache.empty()) {
            const std::string cached = find_cached_lvl_file(effective_cache, info.filename, info.hash);
            if (!cached.empty()) {
                entry.full_path = cached;
                entry.local_present = true;
            }
        }

        catalogs_[static_cast<size_t>(target_cat)].push_back(std::move(entry));
    }

    sort_catalogs(catalogs_);
    rebuild_filter();
}

void MapSelect3D::mark_local_map_cached(const std::string& filename, const std::string& full_path, uint64_t hash) {
    if (filename.empty() || full_path.empty()) return;
    const std::string low = to_lower_ascii(filename);
    for (auto& cat : catalogs_) {
        for (MapCatalogEntry& cur : cat) {
            if (to_lower_ascii(cur.filename) != low) continue;
            cur.full_path = full_path;
            cur.local_present = true;
            if (hash != 0u) cur.hash = hash;
        }
    }
    if (selected_filename_lower_ == low) {
        selected_full_path_ = full_path;
    }
}

std::string MapSelect3D::resolve_preview_png_path(const MapCatalogEntry& entry, bool high_priority) const {
    if (entry.filename.empty()) return {};

    // 1. Live / cached content-addressed HD 640x640 PNG (via MapThumbFetcher or disk cache).
    if (thumb_resolver_) {
        const std::string resolved = thumb_resolver_(entry, high_priority);
        if (!resolved.empty()) return resolved;
    } else if (!map_cache_dir_.empty() && entry.hash != 0u) {
        const std::string cached = lookup_cached_thumb_path(map_cache_dir_, entry.hash);
        if (!cached.empty()) return cached;
    }

    // 2. Bundled prerendered 3D preview PNG on disk (6 official maps in assets/ui_3d/map_previews_3d/).
    const std::string base = fs::path(entry.filename).filename().string();
    const std::string stem = to_lower_ascii(strip_lvl_ext(base));
    if (!is_safe_preview_stem(stem)) return {};

    const std::string rel = "assets/ui_3d/map_previews_3d/preview_" + stem + ".png";
    std::error_code ec;
    if (!data_root_.empty()) {
        std::string full_path = data_root_;
        if (full_path.back() != '/' && full_path.back() != '\\') full_path.push_back('/');
        full_path += rel;
        if (fs::is_regular_file(fs::path(full_path), ec) && !ec) {
            return full_path;
        }
    }
    ec.clear();
    if (fs::is_regular_file(fs::path(rel), ec) && !ec) {
        return rel;
    }
    return {};
}

const MapPreview* MapSelect3D::preview_for(const MapCatalogEntry& entry, int32_t inner,
                                           IRenderer& renderer, const assets::AssetArchive& archive) {
    // Procedural / world preview fallback is used ONLY when no HD PNG exists yet AND `.lvl` is locally present.
    if (inner <= 8 || !entry.local_present || entry.full_path.empty()) return nullptr;
    for (const PreviewCacheEntry& slot : previews_) {
        if (slot.inner == inner && slot.path == entry.full_path) {
            return slot.preview.valid() ? &slot.preview : nullptr;
        }
    }

    PreviewCacheEntry slot{};
    slot.path = entry.full_path;
    slot.inner = inner;

    assets::LevelData level;
    if (level.load_from_file(entry.full_path, nullptr, assets::LevelLimits::for_play_extended())) {
        slot.minutes = level.default_minutes;
        uint8_t mask = 0u;
        for (const auto& sp : level.anthill_spawns) {
            if (sp.team_id < 4u) mask = static_cast<uint8_t>(mask | (1u << sp.team_id));
        }
        uint8_t cnt = 0u;
        for (int t = 0; t < 4; ++t) cnt += ((mask >> t) & 1u) ? 1u : 0u;
        slot.players = cnt > 0u ? cnt : uint8_t{4};

        if (!archive.is_metadata_only()) {
            std::string why;
            slot.preview = render_map_preview_world(renderer, level, inner, &why);
        }
        if (!slot.preview.valid()) {
            slot.preview = render_map_preview_3d_in_box(level, inner);
        }
        if (!slot.preview.valid() && !archive.is_metadata_only()) {
            slot.preview = render_map_preview_in_box(level, archive.get_palette(), inner);
        }
    }

    if (previews_.size() >= kMaxPreviews) previews_.erase(previews_.begin());
    previews_.push_back(std::move(slot));
    return previews_.back().preview.valid() ? &previews_.back().preview : nullptr;
}

}  // namespace ants::app::ui_3d
