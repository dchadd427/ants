#include "ants_app/map_select_3d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "ants_ai/bot_names.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_net/name_rules.hpp"

namespace fs = std::filesystem;

namespace ants::app::ui_3d {

namespace {

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return out;
}

bool ends_with_lvl(const std::string& name) {
    if (name.size() < 4) return false;
    const std::string tail = to_lower_ascii(name.substr(name.size() - 4));
    return tail == ".lvl";
}

std::string strip_lvl_ext(const std::string& filename) {
    if (ends_with_lvl(filename)) return filename.substr(0, filename.size() - 4);
    return filename;
}

uint32_t read_le_u32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t read_le_u16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8));
}

bool is_safe_preview_stem(const std::string& stem) noexcept {
    if (stem.empty() || stem.size() > 64u) return false;
    for (char ch : stem) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

bool read_png_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamsize sz = static_cast<std::streamsize>(in.tellg());
    constexpr std::streamsize kMaxPreviewPngBytes = 16 * 1024 * 1024;
    if (sz <= 0 || sz > kMaxPreviewPngBytes) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), sz));
}

MapPreview load_prerendered_3d_preview(const std::string& data_root, const std::string& filename,
                                       uint32_t cols, uint32_t rows, uint32_t players, int32_t inner) {
    if (inner <= 0 || filename.empty()) return MapPreview{};
    const std::string base = fs::path(filename).filename().string();
    const std::string stem = to_lower_ascii(strip_lvl_ext(base));
    if (!is_safe_preview_stem(stem)) return MapPreview{};

    const std::string rel = "assets/ui_3d/map_previews_3d/preview_" + stem + ".png";
    std::string full_path = rel;
    if (!data_root.empty()) {
        full_path = data_root;
        if (full_path.back() != '/' && full_path.back() != '\\') full_path.push_back('/');
        full_path += rel;
    }

    std::vector<uint8_t> bytes;
    if (!read_png_bytes(full_path, bytes)) {
        if (full_path == rel || !read_png_bytes(rel, bytes)) return MapPreview{};
    }

    DecodedImage img;
    if (!decode_png_rgba(bytes.data(), bytes.size(), img) || img.width <= 0 || img.height <= 0 ||
        img.rgba.size() != static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4u) {
        return MapPreview{};
    }

    const uint32_t fit_cols = cols > 0u ? cols : static_cast<uint32_t>(img.width);
    const uint32_t fit_rows = rows > 0u ? rows : static_cast<uint32_t>(img.height);
    const MapPreviewSize fit = map_preview_fit(fit_cols, fit_rows, inner);
    if (fit.width <= 0 || fit.height <= 0) return MapPreview{};

    std::vector<uint8_t> scaled = box_downscale(img.rgba.data(), img.width, img.height, fit.width, fit.height);
    if (scaled.empty()) return MapPreview{};

    MapPreview out;
    out.width = fit.width;
    out.height = fit.height;
    out.cols = cols;
    out.rows = rows;
    out.players = players;
    out.rendered = true;
    out.rgba = std::move(scaled);
    return out;
}

}  // namespace

// ============================================================================
// Responsive 3-Column Layout Computation
// ============================================================================

MapSelect3DLayout MapSelect3DLayout::compute(int32_t canvas_w, int32_t canvas_h) noexcept {
    MapSelect3DLayout lay{};
    lay.canvas = LayoutRect{0, 0, canvas_w, canvas_h};
    const int32_t pad = 12;
    const int32_t col_gap = 10;
    const int32_t header_h = 38;

    lay.header_bar = LayoutRect{pad, pad, canvas_w - pad * 2, header_h};
    lay.btn_back = LayoutRect{lay.header_bar.right() - 74, lay.header_bar.y + 6, 68, 26};

    // Lobby header controls (Preview 3): Lobby #N pill -> Code pill + Copy -> leader Visibility [Public | Private]
    const int32_t code_x = lay.header_bar.x + 282;
    const int32_t code_w = 152;
    lay.header_code_pill = LayoutRect{code_x, lay.header_bar.y + 7, code_w, 24};
    lay.btn_copy_code = LayoutRect{lay.header_code_pill.right() - 44, lay.header_code_pill.y + 2, 42, 20};
    const int32_t vis_x = lay.header_code_pill.right() + 68;
    lay.btn_vis_public = LayoutRect{vis_x, lay.header_bar.y + 7, 54, 24};
    lay.btn_vis_private = LayoutRect{lay.btn_vis_public.right() + 2, lay.header_bar.y + 7, 54, 24};

    const int32_t body_y = lay.header_bar.bottom() + 10;
    const int32_t body_h = std::max(180, canvas_h - body_y - pad);
    const int32_t body_w = std::max(320, canvas_w - pad * 2);

    // 3-column proportions: Left ~26%, Center ~42%, Right ~29% (remaining ~3% is gaps).
    const int32_t avail_w = body_w - col_gap * 2;
    const int32_t left_w = std::clamp((avail_w * 27) / 100, 175, 340);
    const int32_t right_w = std::clamp((avail_w * 30) / 100, 200, 360);
    const int32_t center_w = std::max(180, avail_w - left_w - right_w);

    const int32_t left_x = pad;
    const int32_t center_x = left_x + left_w + col_gap;
    const int32_t right_x = center_x + center_w + col_gap;

    // Left column: Map Browser Card
    lay.left_card = LayoutRect{left_x, body_y, left_w, body_h};
    const int32_t tab_pad = 8;
    const int32_t tab_y = lay.left_card.y + 10;
    const int32_t tab_h = 24;
    const int32_t tab_gap = 4;
    const int32_t tab_w = (left_w - tab_pad * 2 - tab_gap * 2) / 3;
    for (int i = 0; i < 3; ++i) {
        const int32_t tx = left_x + tab_pad + i * (tab_w + tab_gap);
        const int32_t tw = (i == 2) ? (lay.left_card.right() - tab_pad - tx) : tab_w;
        lay.tab_rects[static_cast<size_t>(i)] = LayoutRect{tx, tab_y, tw, tab_h};
    }

    lay.search_box = LayoutRect{left_x + tab_pad, tab_y + tab_h + 8, left_w - tab_pad * 2, 26};
    lay.search_clear = LayoutRect{lay.search_box.right() - 22, lay.search_box.y + 3, 18, 20};

    const int32_t list_y = lay.search_box.bottom() + 8;
    const int32_t list_h = std::max(60, lay.left_card.bottom() - list_y - 8);
    lay.map_row_h = 25;
    lay.map_scrollbar = LayoutRect{lay.left_card.right() - tab_pad - 6, list_y, 6, list_h};
    lay.map_list = LayoutRect{left_x + tab_pad, list_y, left_w - tab_pad * 2 - 10, list_h};

    // Center column: Stacked Map Preview Card (~55%) + 2-Tab ROOM / HUB CHAT Card (~45%)
    const int32_t stack_gap = 10;
    const int32_t preview_h = std::max(140, ((body_h - stack_gap) * 55) / 100);
    const int32_t chat_h = std::max(120, body_h - stack_gap - preview_h);

    lay.preview_card = LayoutRect{center_x, body_y, center_w, preview_h};
    lay.room_title_box = LayoutRect{center_x + 10, body_y + 8, center_w - 20, 26};
    const int32_t preview_footer_h = 44;
    lay.preview_well = LayoutRect{center_x + 10, body_y + 10, center_w - 20, std::max(64, preview_h - preview_footer_h - 16)};
    lay.preview_well_lobby = LayoutRect{center_x + 10, body_y + 40, center_w - 20, std::max(52, preview_h - preview_footer_h - 46)};

    lay.chat_card = LayoutRect{center_x, lay.preview_card.bottom() + stack_gap, center_w, chat_h};
    const int32_t chat_head_h = (chat_h >= 175) ? 32 : 26;
    const int32_t half_chat_w = center_w / 2;
    lay.chat_tab_room = LayoutRect{center_x, lay.chat_card.y, half_chat_w, chat_head_h};
    lay.chat_tab_hub = LayoutRect{center_x + half_chat_w, lay.chat_card.y, center_w - half_chat_w, chat_head_h};
    lay.chat_hub_body = LayoutRect{center_x, lay.chat_card.y + chat_head_h, center_w, std::max(48, chat_h - chat_head_h)};
    lay.chat_pill_all = LayoutRect{lay.chat_card.right() - 48, lay.chat_card.y + 5, 38, 18};
    const int32_t send_w = 56;
    const int32_t input_h = 26;
    const int32_t input_y = lay.chat_card.bottom() - input_h - 8;
    lay.chat_input = LayoutRect{center_x + 10, input_y, std::max(60, center_w - 20 - send_w - 6), input_h};
    lay.chat_send = LayoutRect{lay.chat_input.right() + 6, input_y, send_w, input_h};
    lay.chat_rate_toast = LayoutRect{center_x + 10, input_y - 25, center_w - 20, 21};
    lay.chat_feed = LayoutRect{center_x + 10, lay.chat_card.y + chat_head_h + 4, center_w - 20,
                               std::max(28, input_y - (lay.chat_card.y + chat_head_h + 10))};

    // Right column: Match Settings Card (PLAYERS & BOTS + RULES + START MATCH)
    lay.right_card = LayoutRect{right_x, body_y, right_w, body_h};
    const int32_t rpad = 12;
    const int32_t inner_w = right_w - rpad * 2;
    int32_t ry = body_y + 28;  // below "PLAYERS & BOTS" header

    const int32_t seat_h = 31;
    const int32_t seat_gap = 4;
    const int32_t pill_w = std::clamp((inner_w * 46) / 100, 92, 124);
    const int32_t dot_w = 18;
    const int32_t dot_h = 20;
    const int32_t dot_gap = 3;
    const int32_t tray_pad = 4;
    const int32_t dots_total_w = 4 * dot_w + 3 * dot_gap;
    const int32_t tray_w = dots_total_w + tray_pad * 2;
    for (int i = 0; i < 4; ++i) {
        const size_t si = static_cast<size_t>(i);
        lay.seat_rows[si] = LayoutRect{right_x + rpad, ry, inner_w, seat_h};
        lay.seat_pills[si] = LayoutRect{right_x + right_w - rpad - pill_w - 4, ry + 4, pill_w, seat_h - 8};
        lay.seat_kick_btns[si] = LayoutRect{right_x + right_w - rpad - 22, ry + (seat_h - 18) / 2, 18, 18};
        const int32_t tray_x = right_x + right_w - rpad - tray_w - 4;
        lay.seat_color_trays[si] = LayoutRect{tray_x, ry + 4, tray_w, seat_h - 8};
        const int32_t dot_y = ry + (seat_h - dot_h) / 2;
        for (int c = 0; c < 4; ++c) {
            lay.seat_color_dots[si][static_cast<size_t>(c)] =
                LayoutRect{tray_x + tray_pad + c * (dot_w + dot_gap), dot_y, dot_w, dot_h};
        }
        ry += seat_h + seat_gap;
    }

    ry += 20;  // divider + "RULES" section header
    const int32_t rule_h = 24;
    const int32_t rule_gap = 4;
    const int32_t ctrl_w = std::clamp((inner_w * 58) / 100, 122, 174);
    const int32_t ctrl_x = right_x + right_w - rpad - ctrl_w;

    // Mode: Highest Score | 187 Kills
    lay.rule_mode_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    const int32_t mode_w1 = (ctrl_w * 58) / 100;
    const int32_t mode_w2 = ctrl_w - mode_w1 - 4;
    lay.btn_mode_score = LayoutRect{ctrl_x, ry + 1, mode_w1, rule_h - 2};
    lay.btn_mode_187 = LayoutRect{ctrl_x + mode_w1 + 4, ry + 1, mode_w2, rule_h - 2};
    ry += rule_h + rule_gap;

    // Teams: dynamic mode pill + Clear / FFA button (replaces legacy 2v2 toggle)
    lay.rule_teams_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    const int32_t tm_pill_w = (ctrl_w * 56) / 100;
    const int32_t tm_clr_w = ctrl_w - tm_pill_w - 4;
    lay.teams_mode_pill = LayoutRect{ctrl_x, ry + 1, tm_pill_w, rule_h - 2};
    lay.btn_teams_clear = LayoutRect{ctrl_x + tm_pill_w + 4, ry + 1, tm_clr_w, rule_h - 2};
    ry += rule_h + rule_gap;

    // Team 1 & Team 2 colony color swatch selector rows (Preview 2)
    const int32_t sw_size = 18;
    const int32_t sw_gap = 5;
    const int32_t sw_total = 4 * sw_size + 3 * sw_gap;
    const int32_t sw_left = std::max(right_x + rpad + 78, ctrl_x + std::max(0, (ctrl_w - sw_total) / 2) - 10);

    lay.rule_team1_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    for (int c = 0; c < 4; ++c) {
        lay.team1_swatches[static_cast<size_t>(c)] =
            LayoutRect{sw_left + c * (sw_size + sw_gap), ry + (rule_h - sw_size) / 2, sw_size, sw_size};
    }
    ry += rule_h + rule_gap;

    lay.rule_team2_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    for (int c = 0; c < 4; ++c) {
        lay.team2_swatches[static_cast<size_t>(c)] =
            LayoutRect{sw_left + c * (sw_size + sw_gap), ry + (rule_h - sw_size) / 2, sw_size, sw_size};
    }
    ry += rule_h + rule_gap;

    // Time Limit (readout pill)
    lay.rule_time_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    ry += rule_h + rule_gap;

    // Fog of War: Off | On (STRICTLY NO 2D Classic toggle!)
    lay.rule_fog_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    const int32_t fog_w = (ctrl_w - 4) / 2;
    lay.btn_fog_off = LayoutRect{ctrl_x, ry + 1, fog_w, rule_h - 2};
    lay.btn_fog_on = LayoutRect{ctrl_x + fog_w + 4, ry + 1, ctrl_w - fog_w - 4, rule_h - 2};

    const int32_t start_h = 38;
    lay.btn_start = LayoutRect{right_x + rpad, lay.right_card.bottom() - start_h - 10, inner_w, start_h};
    lay.notice_box = LayoutRect{right_x + rpad, lay.btn_start.y - 28, inner_w, 22};
    return lay;
}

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
        if (desc_len > 0) {
            std::string desc(desc_len, '\0');
            if (!in.read(&desc[0], desc_len)) return false;
            const size_t nul = desc.find('\0');
            out.description = (nul == std::string::npos) ? desc : desc.substr(0, nul);
        }
    } else {
        in.read(reinterpret_cast<char*>(head + 10), 30);
        if (in.gcount() < 30) return false;
        size_t len = 0;
        while (len < 30 && head[10 + len] != 0) ++len;
        out.description.assign(reinterpret_cast<const char*>(head + 10), len);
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
    if (out.width == 0 || out.height == 0) return false;
    if (out.width > 128 || out.height > 128) out.is_extended = true;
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

        if (default_cat == MapCategory::Original) {
            assets::LevelData lvl;
            if (lvl.load_from_file(item.full_path, nullptr, assets::LevelLimits::for_play_extended())) {
                item.width = lvl.width();
                item.height = lvl.height();
                item.minutes = lvl.default_minutes;
                item.description = lvl.description;
                item.is_extended = lvl.is_extended() || item.width > 128 || item.height > 128;
                uint8_t teams_mask = 0;
                for (const auto& sp : lvl.anthill_spawns) {
                    if (sp.team_id < 4) teams_mask = static_cast<uint8_t>(teams_mask | (1u << sp.team_id));
                }
                uint8_t cnt = 0;
                for (int t = 0; t < 4; ++t) cnt += ((teams_mask >> t) & 1u) ? 1u : 0u;
                item.player_count = cnt > 0 ? cnt : uint8_t{4};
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
    // Order Original tab in classic size order: TINY, SMALL, MEDIUM, GAUNTLET, TREASURE, ISLANDS (matching start_menu.cpp).
    static constexpr std::array<const char*, 6> kClassicOrder = {{
        "tiny.lvl", "small.lvl", "medium.lvl", "gauntlet.lvl", "treasure.lvl", "islands.lvl"
    }};
    auto classic_rank = [](const std::string& filename) -> size_t {
        const std::string low = to_lower_ascii(filename);
        for (size_t i = 0; i < kClassicOrder.size(); ++i) {
            if (low == kClassicOrder[i]) return i;
        }
        return kClassicOrder.size();
    };
    std::stable_sort(catalogs_[0].begin(), catalogs_[0].end(), [&](const MapCatalogEntry& a, const MapCatalogEntry& b) {
        const size_t ra = classic_rank(a.filename);
        const size_t rb = classic_rank(b.filename);
        if (ra != rb) return ra < rb;
        return to_lower_ascii(a.filename) < to_lower_ascii(b.filename);
    });
    scan_directory(comm_dir, MapCategory::Community, catalogs_[1], catalogs_[2]);
    scan_directory(ext_dir, MapCategory::Extended, catalogs_[2], catalogs_[2]);

    category_ = MapCategory::Original;
    search_query_.clear();
    rebuild_filter();

    // Default highlight to TREASURE.LVL if present, matching MapSelectScreen.
    if (!select_by_filename(MapSelectScreen::DEFAULT_MAP_FILE) && !filtered_indices_.empty()) {
        selected_filtered_ = 0;
        selected_full_path_ = catalogs_[0][filtered_indices_[0]].full_path;
    }

    if (local_chat_.empty()) {
        local_chat_.push_back(RoomChatMessage{"", "Welcome to Match Setup. Choose a map and seats to begin.", 255, true});
    }
}

void MapSelect3D::enter(bool animate) noexcept {
    focus_ = Focus::None;
    swallow_t_char_ = false;
    hovered_ = HitTarget{};
    pressed_ = HitTarget{};
    locked_ = false;
    room_title_dirty_ = false;
    room_title_debounce_sec_ = 0.0f;
    chat_tab_ = MatchChatTab::Room;
    hub_chat_.set_input_focused(false);
    room_rate_limiter_.reset();
    if (animate) transition_.trigger(1.0f);
    else transition_.snap_complete();
}

void MapSelect3D::set_room_view(const MapSelectScreen::RoomView& room) {
    const std::string prev_map = room_.map_file;
    room_ = room;
    has_room_slot_states_ = false;
    room_slot_states_.fill(net::SlotState::Empty);
    if (!room_.networked) {
        lobby_meta_ = LobbyRoomMeta{};
        lobby_meta_.seat_teams = seat_teams_;
        room_title_input_.clear();
        room_title_dirty_ = false;
        room_title_debounce_sec_ = 0.0f;
    }
    if (!room_.map_file.empty() && (is_guest() || leads_server_room()) &&
        (room_.map_file != prev_map || selected_map_filename() != room_.map_file)) {
        select_by_filename(room_.map_file);
    }
    if (!room_.status.empty() && !room_.status_input) {
        notice_ = room_.status;
    }
}

void MapSelect3D::set_room_slot_states(const std::array<net::SlotState, 4>& states) noexcept {
    room_slot_states_ = states;
    has_room_slot_states_ = true;
}

void MapSelect3D::set_lobby_room_meta(const LobbyRoomMeta& meta) {
    lobby_meta_ = meta;
    seat_teams_ = sim::valid_seat_teams(meta.seat_teams) ? meta.seat_teams : uint8_t{0};
    lobby_meta_.seat_teams = seat_teams_;
    if (focus_ != Focus::RoomTitle && !room_title_dirty_) {
        room_title_input_ = meta.room_title;
    }
    if (meta.lobby) hub_enabled_ = true;
}

uint8_t MapSelect3D::active_roster_mask() const noexcept {
    uint8_t mask = 0;
    const bool is_lobby = room_.networked && lobby_meta_.lobby;
    for (uint8_t s = 0; s < 4; ++s) {
        bool active = false;
        if (!room_.networked) {
            active = (s == local_seat_) || (seat_choices_[s] != SeatChoice::Empty);
        } else if (is_lobby) {
            active = is_occupied_human(s) || (lobby_meta_.seats[s].plan != net::PlanKind::Nobody);
        } else {
            active = room_.seats[s].occupied || (seat_choices_[s] != SeatChoice::Empty);
        }
        if (active) mask = static_cast<uint8_t>(mask | (1u << s));
    }
    return mask;
}

void MapSelect3D::set_room_title(const std::string& title) {
    const std::string clean = net::sanitize_room_title(title);
    lobby_meta_.room_title = clean;
    if (focus_ != Focus::RoomTitle) {
        room_title_input_ = clean;
        room_title_dirty_ = false;
        room_title_debounce_sec_ = 0.0f;
    }
}

MapSelect3DAction MapSelect3D::take_pending_action() {
    MapSelect3DAction act{};
    if (room_title_dirty_ && room_title_debounce_sec_ <= 0.0f && leads_open_lobby()) {
        room_title_dirty_ = false;
        const std::string clean = net::sanitize_room_title(room_title_input_);
        if (clean != lobby_meta_.room_title) {
            lobby_meta_.room_title = clean;
            act.kind = MapSelect3DActionKind::RoomTitleChanged;
            act.text = clean;
        }
    }
    return act;
}

void MapSelect3D::set_active_chat_tab(MatchChatTab tab) noexcept {
    if (chat_tab_ == tab) return;
    chat_tab_ = tab;
    if (tab == MatchChatTab::Hub) {
        if (focus_ == Focus::Chat) focus_ = Focus::None;
        hub_chat_.clear_unread();
    } else {
        hub_chat_.set_input_focused(false);
    }
}

bool MapSelect3D::lobby_has_any_bot() const noexcept {
    for (uint8_t s = 0; s < 4; ++s) {
        if (is_fixed_bot_seat(s)) return true;
        if (!is_occupied_human(s)) {
            const net::PlanKind pk = lobby_meta_.seats[s].plan;
            if (pk == net::PlanKind::Easy || pk == net::PlanKind::Medium || pk == net::PlanKind::Hard) {
                return true;
            }
        }
    }
    return false;
}

bool MapSelect3D::can_kick_seat(uint8_t seat) const noexcept {
    return leads_open_lobby() && seat < 4 && seat != room_.my_seat && is_occupied_human(seat);
}

LayoutRect MapSelect3D::effective_color_tray(uint8_t seat, const MapSelect3DLayout& lay) const noexcept {
    if (seat >= 4) return LayoutRect{};
    LayoutRect r = lay.seat_color_trays[seat];
    if (can_kick_seat(seat)) r.x -= 22;
    return r;
}

LayoutRect MapSelect3D::effective_color_dot(uint8_t seat, uint8_t target, const MapSelect3DLayout& lay) const noexcept {
    if (seat >= 4 || target >= 4) return LayoutRect{};
    LayoutRect r = lay.seat_color_dots[seat][target];
    if (can_kick_seat(seat)) r.x -= 22;
    return r;
}

DiscordPillLayout MapSelect3D::compute_header_discord_pill(const MapSelect3DLayout& lay,
                                                           const IRenderer* metrics) const noexcept {
    return hub_chat_.compute_discord_pill(lay.btn_back.x - 8, lay.header_bar.y + 6, 26, true, metrics);
}

MapSelect3DAction MapSelect3D::translate_hub_action(const HubPanelAction& act) {
    MapSelect3DAction out{};
    switch (act.kind) {
        case HubPanelActionKind::SendHubChat:
            out.kind = MapSelect3DActionKind::SendHubChat;
            out.text = act.text;
            break;
        case HubPanelActionKind::SignInWithDiscord:
            out.kind = MapSelect3DActionKind::SignInWithDiscord;
            break;
        case HubPanelActionKind::SignOut:
            out.kind = MapSelect3DActionKind::SignOutDiscord;
            break;
        case HubPanelActionKind::ReopenLoginBrowser:
            out.kind = MapSelect3DActionKind::ReopenDiscordLogin;
            break;
        case HubPanelActionKind::CancelLogin:
            out.kind = MapSelect3DActionKind::CancelDiscordLogin;
            break;
        case HubPanelActionKind::None:
            break;
    }
    return out;
}

MapSelect3DAction MapSelect3D::submit_room_chat() {
    MapSelect3DAction act{};
    if (chat_input_.empty()) return act;
    const ChatRateVerdict verdict = room_rate_limiter_.try_send(chat_input_, static_cast<uint64_t>(clock_ms_));
    if (!verdict.allowed) {
        return act;  // Keep draft text intact while showing the amber rate-limit cooldown toast.
    }
    act.kind = MapSelect3DActionKind::SendChat;
    act.text = chat_input_;
    chat_input_.clear();
    return act;
}

net::SlotState MapSelect3D::effective_slot_state(uint8_t seat) const noexcept {
    if (seat >= 4 || !room_.networked) return net::SlotState::Empty;
    if (has_room_slot_states_) return room_slot_states_[seat];
    if (!room_.seats[seat].occupied) return net::SlotState::Empty;
    if (ai::is_reserved_bot_name(room_.seats[seat].name)) return net::SlotState::Bot;
    if (room_.is_host && seat == room_.my_seat) return net::SlotState::Host;
    return net::SlotState::Client;
}

bool MapSelect3D::is_occupied_human(uint8_t seat) const noexcept {
    if (seat >= 4) return false;
    if (!room_.networked) return seat == local_seat_;
    const net::SlotState st = effective_slot_state(seat);
    return st == net::SlotState::Host || st == net::SlotState::Client;
}

bool MapSelect3D::is_fixed_bot_seat(uint8_t seat) const noexcept {
    return seat < 4 && room_.networked && effective_slot_state(seat) == net::SlotState::Bot;
}

bool MapSelect3D::shows_color_picker(uint8_t seat) const noexcept {
    if (locked_ || lobby_meta_.starting || seat >= 4) return false;
    if (!room_.networked) return seat == local_seat_;
    if (is_guest()) return false;
    if (room_.is_host) return is_occupied_human(seat);
    if (leads_server_room()) return effective_slot_state(seat) == net::SlotState::Client;
    return false;
}

bool MapSelect3D::can_move_seat(uint8_t from, uint8_t to) const noexcept {
    if (from >= 4 || to >= 4 || from == to) return false;
    if (!shows_color_picker(from)) return false;
    if (!room_.networked || room_.is_host) return true;
    if (leads_server_room()) {
        const net::SlotState dst = effective_slot_state(to);
        return dst == net::SlotState::Empty || dst == net::SlotState::Client;
    }
    return false;
}

void MapSelect3D::set_network_chat(std::vector<RoomChatMessage> messages) {
    network_chat_ = std::move(messages);
}

void MapSelect3D::append_local_chat(const std::string& sender, const std::string& text, uint8_t team, bool notice) {
    if (text.empty()) return;
    local_chat_.push_back(RoomChatMessage{sender, text, team, notice});
    if (local_chat_.size() > 64) local_chat_.erase(local_chat_.begin());
}

const std::vector<MapCatalogEntry>& MapSelect3D::entries_for(MapCategory cat) const noexcept {
    return catalogs_[static_cast<size_t>(cat)];
}

void MapSelect3D::set_category(MapCategory cat) {
    if (category_ == cat) return;
    category_ = cat;
    scroll_px_ = 0;
    rebuild_filter();
}

void MapSelect3D::set_search_query(const std::string& q) {
    if (search_query_ == q) return;
    search_query_ = q;
    scroll_px_ = 0;
    rebuild_filter();
}

void MapSelect3D::rebuild_filter() noexcept {
    filtered_indices_.clear();
    const auto& list = entries_for(category_);
    const std::string needle = to_lower_ascii(search_query_);
    selected_filtered_ = -1;

    for (size_t i = 0; i < list.size(); ++i) {
        if (needle.empty() ||
            to_lower_ascii(list[i].display_name).find(needle) != std::string::npos ||
            to_lower_ascii(list[i].filename).find(needle) != std::string::npos) {
            if (!selected_full_path_.empty() && list[i].full_path == selected_full_path_) {
                selected_filtered_ = static_cast<int32_t>(filtered_indices_.size());
            }
            filtered_indices_.push_back(i);
        }
    }
    if (selected_filtered_ < 0 && !filtered_indices_.empty()) {
        selected_filtered_ = 0;
        if (selected_full_path_.empty()) {
            selected_full_path_ = list[filtered_indices_[0]].full_path;
        }
    }
    clamp_scroll(last_list_h_, last_row_h_);
}

const MapCatalogEntry* MapSelect3D::selected_entry() const noexcept {
    const auto& list = entries_for(category_);
    if (selected_filtered_ >= 0 && static_cast<size_t>(selected_filtered_) < filtered_indices_.size()) {
        return &list[filtered_indices_[static_cast<size_t>(selected_filtered_)]];
    }
    // Fallback: search across all categories for selected_full_path_.
    if (!selected_full_path_.empty()) {
        for (const auto& cat : catalogs_) {
            for (const auto& e : cat) {
                if (e.full_path == selected_full_path_) return &e;
            }
        }
    }
    if (!catalogs_[0].empty()) return &catalogs_[0][0];
    return nullptr;
}

std::string MapSelect3D::selected_map_path() const {
    if (const MapCatalogEntry* e = selected_entry()) return e->full_path;
    return selected_full_path_;
}

std::string MapSelect3D::selected_map_filename() const {
    if (const MapCatalogEntry* e = selected_entry()) return e->filename;
    return {};
}

bool MapSelect3D::select_by_filename(const std::string& filename) {
    if (filename.empty()) return false;
    const std::string want = to_lower_ascii(filename);
    for (size_t c = 0; c < catalogs_.size(); ++c) {
        for (size_t i = 0; i < catalogs_[c].size(); ++i) {
            if (to_lower_ascii(catalogs_[c][i].filename) == want) {
                category_ = static_cast<MapCategory>(c);
                selected_full_path_ = catalogs_[c][i].full_path;
                search_query_.clear();
                rebuild_filter();
                ensure_selected_visible(last_list_h_, last_row_h_);
                return true;
            }
        }
    }
    return false;
}

void MapSelect3D::clamp_scroll(int32_t list_h, int32_t row_h) noexcept {
    const int32_t content_h = static_cast<int32_t>(filtered_indices_.size()) * row_h;
    const int32_t max_scroll = std::max(0, content_h - list_h);
    scroll_px_ = std::clamp(scroll_px_, 0, max_scroll);
}

void MapSelect3D::ensure_selected_visible(int32_t list_h, int32_t row_h) noexcept {
    if (selected_filtered_ < 0 || list_h <= 0 || row_h <= 0) return;
    const int32_t row_top = selected_filtered_ * row_h;
    const int32_t row_bot = row_top + row_h;
    if (row_top < scroll_px_) scroll_px_ = row_top;
    else if (row_bot > scroll_px_ + list_h) scroll_px_ = row_bot - list_h;
    clamp_scroll(list_h, row_h);
}

void MapSelect3D::update(float dt_seconds) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    clock_ms_ += static_cast<double>(dt) * 1000.0;
    pulse_sec_ += dt;
    swallow_t_char_ = false;
    transition_.update(dt);
    if (room_title_dirty_ && room_title_debounce_sec_ > 0.0f) {
        room_title_debounce_sec_ = std::max(0.0f, room_title_debounce_sec_ - dt);
    }
    if (hub_enabled_) {
        hub_chat_.update(dt);
    }

    const float target_start = (hovered_.kind == HitKind::StartMatch && can_start_match()) ? 1.0f : 0.0f;
    const float rate = dt * 8.0f;
    if (start_glow_ < target_start) start_glow_ = std::min(target_start, start_glow_ + rate);
    else if (start_glow_ > target_start) start_glow_ = std::max(target_start, start_glow_ - rate);
}

MapSelect3D::HitTarget MapSelect3D::hit_test(int32_t x, int32_t y, const MapSelect3DLayout& lay) const noexcept {
    if (lay.btn_back.contains(x, y)) return HitTarget{HitKind::Back, -1};
    if (room_.networked && lobby_meta_.lobby) {
        if (!lobby_meta_.room_code.empty() && lay.btn_copy_code.contains(x, y)) {
            return HitTarget{HitKind::CopyCode, -1};
        }
        if (leads_open_lobby()) {
            if (lay.btn_vis_public.contains(x, y)) return HitTarget{HitKind::VisPublic, -1};
            if (lay.btn_vis_private.contains(x, y)) return HitTarget{HitKind::VisPrivate, -1};
            if (lay.room_title_box.contains(x, y)) return HitTarget{HitKind::RoomTitleBox, -1};
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (lay.tab_rects[static_cast<size_t>(i)].contains(x, y)) {
            return HitTarget{static_cast<HitKind>(static_cast<uint8_t>(HitKind::Tab0) + i), -1};
        }
    }
    if (!search_query_.empty() && lay.search_clear.contains(x, y)) return HitTarget{HitKind::SearchClear, -1};
    if (lay.search_box.contains(x, y)) return HitTarget{HitKind::SearchBox, -1};
    if (lay.map_list.contains(x, y)) {
        const int32_t rel_y = (y - lay.map_list.y) + scroll_px_;
        const int32_t idx = (lay.map_row_h > 0) ? (rel_y / lay.map_row_h) : -1;
        if (idx >= 0 && static_cast<size_t>(idx) < filtered_indices_.size()) {
            return HitTarget{HitKind::MapRow, idx};
        }
    }
    if (hub_enabled_) {
        if (lay.chat_tab_room.contains(x, y)) return HitTarget{HitKind::ChatTabRoom, -1};
        if (lay.chat_tab_hub.contains(x, y)) return HitTarget{HitKind::ChatTabHub, -1};
    }
    if (!hub_enabled_ || chat_tab_ == MatchChatTab::Room) {
        if (lay.chat_input.contains(x, y)) return HitTarget{HitKind::ChatInput, -1};
        if (lay.chat_send.contains(x, y)) return HitTarget{HitKind::ChatSend, -1};
    }
    for (int i = 0; i < 4; ++i) {
        const size_t si = static_cast<size_t>(i);
        const uint8_t seat = static_cast<uint8_t>(i);
        if (can_kick_seat(seat) && lay.seat_kick_btns[si].contains(x, y)) {
            return HitTarget{HitKind::SeatKick, i, -1};
        }
        if (shows_color_picker(seat)) {
            for (int c = 0; c < 4; ++c) {
                if (effective_color_dot(seat, static_cast<uint8_t>(c), lay).contains(x, y)) {
                    return HitTarget{HitKind::SeatColorDot, i, c};
                }
            }
        }
        if (lay.seat_rows[si].contains(x, y)) {
            return HitTarget{static_cast<HitKind>(static_cast<uint8_t>(HitKind::SeatRow0) + i), i, -1};
        }
    }
    if (lay.btn_mode_score.contains(x, y)) return HitTarget{HitKind::ModeScore, -1};
    if (lay.btn_mode_187.contains(x, y)) return HitTarget{HitKind::Mode187, -1};
    if (lay.btn_teams_clear.contains(x, y)) return HitTarget{HitKind::TeamsClear, -1};
    for (int c = 0; c < 4; ++c) {
        if (lay.team1_swatches[static_cast<size_t>(c)].contains(x, y)) return HitTarget{HitKind::Team1Swatch, -1, c};
        if (lay.team2_swatches[static_cast<size_t>(c)].contains(x, y)) return HitTarget{HitKind::Team2Swatch, -1, c};
    }
    if (lay.btn_fog_on.contains(x, y)) return HitTarget{HitKind::FogOn, -1};
    if (lay.btn_fog_off.contains(x, y)) return HitTarget{HitKind::FogOff, -1};
    if (lay.btn_start.contains(x, y)) return HitTarget{HitKind::StartMatch, -1};
    return HitTarget{};
}

void MapSelect3D::on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) {
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        hub_chat_.on_modal_mouse_move(x, y, canvas_w, canvas_h);
        return;
    }
    const MapSelect3DLayout lay = MapSelect3DLayout::compute(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;
    hovered_ = hit_test(x, y, lay);
    if (hub_enabled_) {
        hub_chat_.on_pill_mouse_move(x, y, compute_header_discord_pill(lay));
        if (chat_tab_ == MatchChatTab::Hub) {
            hub_chat_.on_mouse_move(x, y, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom);
        }
    }
}

bool MapSelect3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) {
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return hub_chat_.on_modal_mouse_down(x, y, button, canvas_w, canvas_h);
    }
    if (button != SDL_BUTTON_LEFT) return false;
    const MapSelect3DLayout lay = MapSelect3DLayout::compute(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;

    if (hub_enabled_) {
        const DiscordPillLayout pill = compute_header_discord_pill(lay);
        if (hub_chat_.on_pill_mouse_down(x, y, button, pill)) {
            focus_ = Focus::None;
            hub_chat_.set_input_focused(false);
            pressed_ = HitTarget{};
            return true;
        }
        if (chat_tab_ == MatchChatTab::Hub && lay.chat_hub_body.contains(x, y)) {
            focus_ = Focus::None;
            pressed_ = HitTarget{};
            return hub_chat_.on_mouse_down(x, y, button, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom);
        }
        hub_chat_.set_input_focused(false);
    }

    hovered_ = hit_test(x, y, lay);
    pressed_ = hovered_;

    const bool was_title_focused = (focus_ == Focus::RoomTitle);
    if (hovered_.kind == HitKind::RoomTitleBox && leads_open_lobby()) {
        focus_ = Focus::RoomTitle;
        swallow_t_char_ = false;
        return true;
    }
    if (was_title_focused && room_title_dirty_) {
        room_title_debounce_sec_ = 0.0f;
    }
    if (hovered_.kind == HitKind::SearchBox) {
        focus_ = Focus::Search;
        swallow_t_char_ = false;
        return true;
    }
    if (hovered_.kind == HitKind::ChatInput || hovered_.kind == HitKind::ChatSend) {
        focus_ = Focus::Chat;
        swallow_t_char_ = false;
        return true;
    }
    focus_ = Focus::None;
    swallow_t_char_ = false;
    if (hovered_.kind == HitKind::SeatKick) {
        return can_kick_seat(static_cast<uint8_t>(hovered_.row_index));
    }
    if (hovered_.kind == HitKind::SeatColorDot) {
        return can_move_seat(static_cast<uint8_t>(hovered_.row_index), static_cast<uint8_t>(hovered_.sub_index));
    }
    if (hovered_.kind >= HitKind::SeatRow0 && hovered_.kind <= HitKind::SeatRow3) {
        const uint8_t seat = static_cast<uint8_t>(hovered_.row_index);
        if (locked_ || lobby_meta_.starting || is_guest() || seat >= 4) return false;
        if (room_.networked) {
            if (lobby_meta_.lobby) return !is_occupied_human(seat) && leads_open_lobby();
            return !room_.seats[seat].occupied && (room_.is_host || room_.leader);
        }
        return seat != local_seat_;
    }
    return hovered_.kind != HitKind::None;
}

MapSelect3DAction MapSelect3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) {
    MapSelect3DAction act{};
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_mouse_up(x, y, button, canvas_w, canvas_h));
    }
    if (button != SDL_BUTTON_LEFT) return act;
    const MapSelect3DLayout lay = MapSelect3DLayout::compute(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;

    if (hub_enabled_) {
        const HubPanelAction pill_act = hub_chat_.on_pill_mouse_up(x, y, button, compute_header_discord_pill(lay));
        if (pill_act.kind != HubPanelActionKind::None) return translate_hub_action(pill_act);
        if (chat_tab_ == MatchChatTab::Hub) {
            const HubPanelAction hub_act = hub_chat_.on_mouse_up(x, y, button, lay.chat_hub_body,
                                                                 HubChatPanelStyle::EmbeddedInRoom);
            if (hub_act.kind != HubPanelActionKind::None) return translate_hub_action(hub_act);
        }
    }

    const HitTarget was = pressed_;
    pressed_ = HitTarget{};
    const HitTarget now = hit_test(x, y, lay);
    hovered_ = now;
    if (was.kind == HitKind::None || was != now) return act;

    switch (now.kind) {
        case HitKind::Back:
            act.kind = MapSelect3DActionKind::Back;
            return act;
        case HitKind::CopyCode:
            if (!lobby_meta_.room_code.empty()) {
                copy_feedback_until_ms_ = clock_ms_ + 2000.0;
                act.kind = MapSelect3DActionKind::CopyRoomCode;
                act.text = lobby_meta_.room_code;
            }
            return act;
        case HitKind::VisPublic:
            if (leads_open_lobby() && !lobby_meta_.is_public) {
                lobby_meta_.is_public = true;
                act.kind = MapSelect3DActionKind::VisibilityChanged;
                act.flag = true;
            }
            return act;
        case HitKind::VisPrivate:
            if (leads_open_lobby() && lobby_meta_.is_public) {
                lobby_meta_.is_public = false;
                act.kind = MapSelect3DActionKind::VisibilityChanged;
                act.flag = false;
            }
            return act;
        case HitKind::Tab0:
            set_category(MapCategory::Original);
            return act;
        case HitKind::Tab1:
            set_category(MapCategory::Community);
            return act;
        case HitKind::Tab2:
            set_category(MapCategory::Extended);
            return act;
        case HitKind::SearchClear:
            set_search_query("");
            focus_ = Focus::Search;
            return act;
        case HitKind::MapRow: {
            if (!can_change_map()) return act;
            if (now.row_index >= 0 && static_cast<size_t>(now.row_index) < filtered_indices_.size()) {
                selected_filtered_ = now.row_index;
                const MapCatalogEntry& chosen = entries_for(category_)[filtered_indices_[static_cast<size_t>(now.row_index)]];
                selected_full_path_ = chosen.full_path;
                act.kind = MapSelect3DActionKind::MapChanged;
                act.text = chosen.filename;
            }
            return act;
        }
        case HitKind::ChatTabRoom:
            set_active_chat_tab(MatchChatTab::Room);
            return act;
        case HitKind::ChatTabHub:
            set_active_chat_tab(MatchChatTab::Hub);
            return act;
        case HitKind::ChatSend: {
            focus_ = Focus::Chat;
            return submit_room_chat();
        }
        case HitKind::SeatKick: {
            const uint8_t seat = static_cast<uint8_t>(now.row_index);
            if (can_kick_seat(seat)) {
                act.kind = MapSelect3DActionKind::KickSeat;
                act.seat = seat;
            }
            return act;
        }
        case HitKind::SeatColorDot: {
            const uint8_t from = static_cast<uint8_t>(now.row_index);
            const uint8_t to = static_cast<uint8_t>(now.sub_index);
            if (can_move_seat(from, to)) {
                act.kind = MapSelect3DActionKind::MoveSeat;
                act.seat = from;
                act.value = to;
            }
            return act;
        }
        case HitKind::SeatRow0:
        case HitKind::SeatRow1:
        case HitKind::SeatRow2:
        case HitKind::SeatRow3: {
            const uint8_t seat = static_cast<uint8_t>(now.row_index);
            if (locked_ || lobby_meta_.starting || is_guest() || seat >= 4) return act;
            if (room_.networked && lobby_meta_.lobby) {
                if (is_occupied_human(seat) || !leads_open_lobby()) return act;
                const uint8_t cur = static_cast<uint8_t>(lobby_meta_.seats[seat].plan);
                uint8_t next = static_cast<uint8_t>((cur + 1u) % (net::kPlanKindLast + 1u));
                if (fog_of_war_ && next >= static_cast<uint8_t>(net::PlanKind::Easy) &&
                    next <= static_cast<uint8_t>(net::PlanKind::Hard)) {
                    next = static_cast<uint8_t>(net::PlanKind::Nobody);
                    notice_ = "Turn off Fog of War to add bots.";
                }
                lobby_meta_.seats[seat].plan = static_cast<net::PlanKind>(next);
                const uint8_t masked = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
                seat_teams_ = masked;
                lobby_meta_.seat_teams = masked;
                act.kind = MapSelect3DActionKind::SeatPlanChanged;
                act.seat = seat;
                act.value = next;
                return act;
            }
            if (room_.networked) {
                if (room_.seats[seat].occupied) return act;
                if (room_.is_host || room_.leader) {
                    const uint8_t next = static_cast<uint8_t>((static_cast<uint8_t>(seat_choices_[seat]) + 1u) % kSeatChoiceCount);
                    seat_choices_[seat] = static_cast<SeatChoice>(next);
                    seat_teams_ = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
                    lobby_meta_.seat_teams = seat_teams_;
                    act.kind = MapSelect3DActionKind::SeatBotChanged;
                    act.seat = seat;
                    act.value = next;
                }
                return act;
            }
            if (seat == local_seat_) return act;
            const uint8_t next = static_cast<uint8_t>((static_cast<uint8_t>(seat_choices_[seat]) + 1u) % kSeatChoiceCount);
            seat_choices_[seat] = static_cast<SeatChoice>(next);
            seat_teams_ = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
            lobby_meta_.seat_teams = seat_teams_;
            act.kind = MapSelect3DActionKind::SeatBotChanged;
            act.seat = seat;
            act.value = next;
            return act;
        }
        case HitKind::ModeScore:
            if (can_change_rules() && game_mode_ != 0) {
                game_mode_ = 0;
                act.kind = MapSelect3DActionKind::ModeChanged;
                act.value = 0;
            }
            return act;
        case HitKind::Mode187:
            if (can_change_rules() && game_mode_ != 1) {
                game_mode_ = 1;
                act.kind = MapSelect3DActionKind::ModeChanged;
                act.value = 1;
            }
            return act;
        case HitKind::TeamsClear:
            if (can_change_rules() && seat_teams_ != 0) {
                seat_teams_ = 0;
                lobby_meta_.seat_teams = 0;
                act.kind = MapSelect3DActionKind::TeamsChanged;
                act.value = 0;
            }
            return act;
        case HitKind::Team1Swatch:
        case HitKind::Team2Swatch: {
            if (!can_change_rules() || now.sub_index < 0 || now.sub_index >= 4) return act;
            const uint8_t seat = static_cast<uint8_t>(now.sub_index);
            const uint8_t target_team = (now.kind == HitKind::Team1Swatch) ? sim::kSeatTeam1 : sim::kSeatTeam2;
            const uint8_t next = sim::toggle_seat_in_team(seat_teams_, seat, target_team, active_roster_mask());
            if (next != seat_teams_) {
                seat_teams_ = next;
                lobby_meta_.seat_teams = next;
                act.kind = MapSelect3DActionKind::TeamsChanged;
                act.value = next;
            }
            return act;
        }
        case HitKind::FogOn:
            if (can_change_rules() && !fog_of_war_) {
                if (room_.networked && lobby_meta_.lobby && lobby_has_any_bot()) {
                    notice_ = net::kNoticeFillFog;
                    return act;
                }
                fog_of_war_ = true;
                act.kind = MapSelect3DActionKind::FogChanged;
                act.flag = true;
            }
            return act;
        case HitKind::FogOff:
            if (can_change_rules() && fog_of_war_) {
                fog_of_war_ = false;
                act.kind = MapSelect3DActionKind::FogChanged;
                act.flag = false;
            }
            return act;
        case HitKind::StartMatch:
            if (can_start_match()) {
                act.kind = MapSelect3DActionKind::StartMatch;
                act.text = selected_map_path();
            }
            return act;
        default:
            return act;
    }
}

void MapSelect3D::on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) {
    if (wheel_y == 0 || (hub_enabled_ && hub_chat_.is_login_modal_open())) return;
    const MapSelect3DLayout lay = MapSelect3DLayout::compute(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;
    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub &&
        hub_chat_.on_mouse_wheel(wheel_y, x, y, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom)) {
        return;
    }
    if (lay.left_card.contains(x, y)) {
        scroll_px_ -= wheel_y * lay.map_row_h * 2;
        clamp_scroll(lay.map_list.h, lay.map_row_h);
    }
}

MapSelect3DAction MapSelect3D::on_key(SDL_Keycode key, uint16_t modifiers, bool repeat) {
    MapSelect3DAction act{};
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_key(key, repeat));
    }
    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub && hub_chat_.is_input_focused()) {
        return translate_hub_action(hub_chat_.on_key(key, modifiers, repeat));
    }
    const bool accel = (modifiers & (KMOD_CTRL | KMOD_GUI)) != 0;

    if (focus_ == Focus::Search) {
        if (key == SDLK_ESCAPE) {
            if (!search_query_.empty()) set_search_query("");
            else focus_ = Focus::None;
            return act;
        }
        if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            focus_ = Focus::None;
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            if (accel) set_search_query("");
            else if (!search_query_.empty()) {
                std::string next = search_query_;
                next.pop_back();
                set_search_query(next);
            }
            return act;
        }
        return act;
    }

    if (focus_ == Focus::RoomTitle) {
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            focus_ = Focus::None;
            room_title_dirty_ = false;
            room_title_debounce_sec_ = 0.0f;
            if (leads_open_lobby()) {
                const std::string clean = net::sanitize_room_title(room_title_input_);
                room_title_input_ = clean;
                if (clean != lobby_meta_.room_title) {
                    lobby_meta_.room_title = clean;
                    act.kind = MapSelect3DActionKind::RoomTitleChanged;
                    act.text = clean;
                }
            }
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            if (accel) {
                room_title_input_.clear();
            } else if (!room_title_input_.empty()) {
                // Pop one UTF-8 code point cleanly
                while (!room_title_input_.empty()) {
                    const uint8_t b = static_cast<uint8_t>(room_title_input_.back());
                    room_title_input_.pop_back();
                    if ((b & 0xC0u) != 0x80u) break;
                }
            }
            room_title_dirty_ = true;
            room_title_debounce_sec_ = 0.5f;
            return act;
        }
        return act;
    }

    if (focus_ == Focus::Chat) {
        if (key == SDLK_ESCAPE) {
            focus_ = Focus::None;
            swallow_t_char_ = false;
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            swallow_t_char_ = false;
            if (accel) chat_input_.clear();
            else if (!chat_input_.empty()) chat_input_.pop_back();
            return act;
        }
        if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
            swallow_t_char_ = false;
            return submit_room_chat();
        }
        return act;
    }

    // Unfocused screen navigation keys.
    if (!repeat && key == SDLK_t && !accel && (modifiers & KMOD_ALT) == 0) {
        chat_tab_ = MatchChatTab::Room;
        focus_ = Focus::Chat;
        swallow_t_char_ = true;
        return act;
    }
    if (!repeat && key == SDLK_ESCAPE) {
        act.kind = MapSelect3DActionKind::Back;
        return act;
    }
    if ((key == SDLK_UP || key == SDLK_DOWN) && can_change_map() && !filtered_indices_.empty()) {
        const int32_t count = static_cast<int32_t>(filtered_indices_.size());
        const int32_t cur = std::clamp(selected_filtered_, 0, count - 1);
        const int32_t next = (cur + (key == SDLK_DOWN ? 1 : count - 1)) % count;
        selected_filtered_ = next;
        const MapCatalogEntry& chosen = entries_for(category_)[filtered_indices_[static_cast<size_t>(next)]];
        selected_full_path_ = chosen.full_path;
        ensure_selected_visible(last_list_h_, last_row_h_);
        act.kind = MapSelect3DActionKind::MapChanged;
        act.text = chosen.filename;
        return act;
    }
    if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER) && can_start_match()) {
        act.kind = MapSelect3DActionKind::StartMatch;
        act.text = selected_map_path();
        return act;
    }
    return act;
}

void MapSelect3D::on_text(const std::string& text) {
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) return;
    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub && hub_chat_.is_input_focused()) {
        hub_chat_.on_text(text);
        return;
    }
    if (focus_ == Focus::None) return;
    if (focus_ == Focus::Chat && swallow_t_char_ && (text == "t" || text == "T")) {
        swallow_t_char_ = false;
        return;
    }
    swallow_t_char_ = false;

    if (focus_ == Focus::RoomTitle) {
        std::vector<uint32_t> cur_pts;
        net::decode_utf8(room_title_input_, cur_pts);
        std::vector<uint32_t> add_pts;
        if (!net::decode_utf8(text, add_pts)) return;
        bool added = false;
        for (const uint32_t cp : add_pts) {
            if (!net::is_name_code_point(cp) || cp == '<' || cp == '>') continue;
            if (cur_pts.size() >= net::kMaxRoomTitleChars) break;
            std::string piece;
            net::append_utf8(piece, cp);
            if (room_title_input_.size() + piece.size() > net::kMaxRoomTitleBytes) break;
            room_title_input_ += piece;
            cur_pts.push_back(cp);
            added = true;
        }
        if (added) {
            room_title_dirty_ = true;
            room_title_debounce_sec_ = 0.5f;
        }
        return;
    }

    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c > 0x7E) continue;
        if (focus_ == Focus::Search) {
            if (search_query_.size() < 48) {
                std::string next = search_query_;
                next.push_back(static_cast<char>(c));
                set_search_query(next);
            }
        } else if (focus_ == Focus::Chat) {
            if (chat_input_.size() < 100) {
                chat_input_.push_back(static_cast<char>(c));
            }
        }
    }
}

const MapPreview* MapSelect3D::preview_for(const MapCatalogEntry& entry, int32_t inner,
                                           IRenderer& renderer, const assets::AssetArchive& archive) {
    if (inner <= 8 || entry.full_path.empty()) return nullptr;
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
        uint8_t mask = 0;
        for (const auto& sp : level.anthill_spawns) {
            if (sp.team_id < 4) mask = static_cast<uint8_t>(mask | (1u << sp.team_id));
        }
        uint8_t cnt = 0;
        for (int t = 0; t < 4; ++t) cnt += ((mask >> t) & 1u) ? 1u : 0u;
        slot.players = cnt > 0 ? cnt : uint8_t{4};

        const std::string fname = !entry.filename.empty()
            ? entry.filename
            : fs::path(entry.full_path).filename().string();

        if (!archive.is_metadata_only()) {
            std::string why;
            slot.preview = render_map_preview_world(renderer, level, inner, &why);
        }
        if (!slot.preview.valid()) {
            slot.preview = load_prerendered_3d_preview(data_root_, fname, level.width(), level.height(),
                                                       static_cast<uint32_t>(slot.players), inner);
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
