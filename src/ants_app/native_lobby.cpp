#include "ants_app/native_lobby.hpp"
#include "ants_app/application.hpp"
#include "backyard_3d.hpp"
#include "ants_net/address.hpp"
#include <algorithm>
#include <filesystem>
#include <cmath>

namespace ants::app {
namespace {
using Id = NativeLobby::Id;
using Rect = LayoutRect;
using Color = assets::ColorRGBA;
using Font = FontSize;
constexpr size_t per_page = 5;
Rect scale(Rect b, int w, int h) {
    const int unit = std::min(w * 9, h * 16);
    auto px = [unit](int v) { return v * unit / 11520; };
    return {(w - px(1280)) / 2 + px(b.x), (h - px(720)) / 2 + px(b.y), px(b.w), px(b.h)};
}
std::string upper(std::string s) {
    for (char &c : s)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return s;
}
std::string biome(const std::string &file, bool elev) {
    const auto key = upper(file);
    if (key == "VOLCANO.LVL")
        return "CALDERA";
    if (key == "GRANDCANYON.LVL")
        return "CANYON";
    if (key == "ISLANDS.LVL")
        return "COAST";
    return elev ? "ELEVATED" : "CLASSIC";
}
bool human(const net::RoomMsg &room, size_t i) {
    return room.slots[i].state != net::SlotState::Empty;
}
} // namespace
std::vector<NativeLobby::Widget> NativeLobby::layout(int w, int h, bool staging) {
    std::vector<Widget> out;
    auto add = [&](Id id, int x, int y, int width, int height, size_t i = 0) {
        out.push_back({id, scale({x, y, width, height}, w, h), i});
    };
    add(Id::Back, 1054, 80, 122, 38);
    if (!staging) {
        add(Id::Filter, 643, 161, 183, 34);
        for (size_t i = 0; i < per_page; ++i)
            add(Id::Row, 104, 237 + static_cast<int>(i) * 62, 722, 56, i);
        add(Id::Previous, 650, 565, 82, 34);
        add(Id::Next, 740, 565, 86, 34);
        add(Id::Server, 876, 231, 211, 36);
        add(Id::Refresh, 1094, 231, 82, 36);
        add(Id::Code, 876, 305, 211, 36);
        add(Id::Join, 1094, 305, 82, 36);
        add(Id::Title, 876, 420, 300, 37);
        add(Id::Visibility, 876, 468, 107, 40);
        add(Id::Create, 991, 468, 185, 40);
        add(Id::Preview, 876, 559, 300, 40);
    } else {
        add(Id::Copy, 870, 80, 173, 38);
        for (size_t i = 0; i < 4; ++i)
            add(Id::Seat, 104, 209 + static_cast<int>(i) * 54, 569, 49, i);
        add(Id::Chat, 104, 561, 481, 38);
        add(Id::Send, 593, 561, 80, 38);
        add(Id::Search, 851, 161, 175, 34);
        add(Id::Previous, 1034, 161, 67, 34);
        add(Id::Next, 1108, 161, 68, 34);
        for (size_t i = 0; i < per_page; ++i)
            add(Id::Map, 723, 209 + static_cast<int>(i) * 47, 453, 42, i);
        add(Id::Mode, 723, 461, 453, 43);
        add(Id::Start, 723, 548, 453, 51);
    }
    return out;
}
NativeLobby::Widget NativeLobby::hit(int w, int h, bool staging, int x, int y) {
    for (auto b : layout(w, h, staging))
        if (b.box.contains(x, y))
            return b;
    return {};
}
void NativeLobby::add_map(const std::string &file, bool elevated) {
    if (file.size() <= 4 || upper(file.substr(file.size() - 4)) != ".LVL")
        return;
    const auto key = upper(file);
    if (!known_.insert(key).second)
        return;
    if (key.find(upper(query_)) != std::string::npos)
        matches_.push_back(maps_.size());
    maps_.push_back({file, biome(file, elevated)});
}
std::vector<NativeLobby::Map> NativeLobby::discover(const std::vector<std::string> &dirs) {
    namespace fs = std::filesystem;
    NativeLobby result;
    for (const auto &dir : dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec))
                continue;
            auto path = it->path();
            if (upper(path.extension().string()) != ".LVL")
                continue;
            auto side = path;
            side.replace_extension(".elev.json");
            result.add_map(path.filename().string(),
                           fs::is_regular_file(side, ec) || fs::is_regular_file(path.string() + ".elev.json", ec));
            ec.clear();
        }
    }
    auto rank = [](const Map &m) {
        const auto f = upper(m.file);
        if (f == "VOLCANO.LVL")
            return 0;
        if (f == "GRANDCANYON.LVL")
            return 1;
        if (f == "ISLANDS.LVL")
            return 2;
        if (f == "TREASURE.LVL")
            return 3;
        if (f == "GAUNTLET.LVL")
            return 4;
        if (f == "TINY.LVL" || f == "SMALL.LVL" || f == "MEDIUM.LVL" || f == "RAMPDEMO.LVL")
            return 5;
        return m.badge == "ELEVATED" ? 6 : 7;
    };
    std::sort(result.maps_.begin(), result.maps_.end(),
              [&](const Map &a, const Map &b) { return rank(a) == rank(b) ? a.file < b.file : rank(a) < rank(b); });
    return result.maps_;
}
bool NativeLobby::joinable(const Card &c) {
    return c.kind == ui_3d::LobbyCardKind::OpenPublic && !c.room_code.empty() && c.free_seats > 0 &&
           c.people + c.bots < c.capacity;
}
std::vector<const NativeLobby::Card *> NativeLobby::rows(const Directory &directory) const {
    std::vector<const Card *> result;
    for (auto &c : (preview_ ? demo_directory_ : directory).cards)
        if (!open_only_ || joinable(c))
            result.push_back(&c);
    return result;
}
std::string NativeLobby::format(const net::ChatLine &line) {
    return (line.notice() ? "Room" : line.name) + "   " + line.text;
}
bool NativeLobby::change(net::PlanMsg &plan, const net::RoomMsg &room, const Intent &intent) {
    if (room.you >= 4 || room.leader != room.you || room.starting() || !room.lobby())
        return false;
    plan = {room.map_name, room.plan,          room.seat_teams,       room.mode, room.fog, room.room_title,
            room.lighting, room.custom_colors, room.countdown_seconds};
    if (intent.id == Id::Mode)
        plan.mode = room.mode == 0 ? 1 : 0;
    else if (intent.id == Id::Map && !intent.text.empty())
        plan.map_name = intent.text;
    else if (intent.id == Id::Seat && intent.index < 4 && !human(room, intent.index)) {
        auto &kind = plan.plan[intent.index];
        kind = static_cast<net::PlanKind>((static_cast<int>(kind) + 1) % 5);
        if (room.fog && kind == net::PlanKind::Easy)
            kind = net::PlanKind::Nobody;
    } else
        return false;
    return true;
}
void NativeLobby::enter(std::string address, const std::vector<std::string> &dirs, int preview) {
    *this = NativeLobby{};
    server = std::move(address);
    for (const auto &map : discover(dirs))
        add_map(map.file, map.badge == "ELEVATED");
    if (preview)
        demo(preview);
}
void NativeLobby::filter_maps() {
    page_ = 0;
    matches_.clear();
    const auto key = upper(query_);
    for (size_t i = 0; i < maps_.size(); ++i) {
        if (upper(maps_[i].file).find(key) != std::string::npos)
            matches_.push_back(i);
    }
}
void NativeLobby::stage() {
    query_.clear();
    history_ = 0;
    chat_.clear();
    focus_ = Id::None;
    pressed_ = {};
    filter_maps();
}
void NativeLobby::demo(int screen) {
    stage();
    preview_ = screen;
    page_ = 0;
    focus_ = Id::None;
    message_.clear();
    demo_directory_ = {};
    const char *titles[] = {"Ember Expedition", "The Long Trail", "Tidal Raiders", "After the Rain", "The Orchard"};
    const char *files[] = {"VOLCANO.LVL", "GRANDCANYON.LVL", "ISLANDS.LVL", "TREASURE.LVL", "GAUNTLET.LVL"};
    const char *hosts[] = {"Holly", "Finch", "Juniper", "Moss", "Basil"};
    for (size_t i = 0; i < 5; ++i) {
        Card c;
        c.room_title = titles[i];
        c.map_file = files[i];
        c.host_name = hosts[i];
        c.room_code = "room-" + std::to_string(i + 1);
        c.people = i % 2 == 0 ? 2 : 1;
        c.bots = i == 1 ? 2 : 0;
        c.game_mode = static_cast<uint8_t>(i % 2);
        if (i == 3)
            c.kind = ui_3d::LobbyCardKind::LiveMatch;
        if (i == 4)
            c.kind = ui_3d::LobbyCardKind::LockedPrivate;
        demo_directory_.cards.push_back(c);
    }
    demo_room_ = {};
    demo_room_.flags = net::kRoomLobby | net::kRoomPublic;
    demo_room_.leader = demo_room_.you = 0;
    demo_room_.room_title = titles[0];
    demo_room_.map_name = files[0];
    demo_room_.slots[0] = {net::SlotState::Client, "Holly"};
    demo_room_.slots[1] = {net::SlotState::Client, "Finch"};
    demo_room_.ready = 2;
    demo_room_.plan[2] = net::PlanKind::Medium;
    demo_chat_ = {{0, "Holly", "Take the upper trail. I'll guard the nest."},
                  {1, "Finch", "On it. Watch the lava near the crossing!"},
                  {255, "", "Finch is ready."}};
}
NativeLobby::Intent NativeLobby::input(const SDL_Event &e, int w, int h, const Directory &directory,
                                       const net::RoomMsg *live) {
    const auto *room = preview_room() ? &demo_room_ : live;
    auto back = [&]() -> Intent {
        if (preview_) {
            demo(preview_ - 1);
            return {};
        }
        return {Id::Back, {}, 0};
    };
    Widget target{};
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        hover_ = hit(w, h, room != nullptr, static_cast<int>(e.motion.x), static_cast<int>(e.motion.y));
        return {};
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (e.button.button != SDL_BUTTON_LEFT)
            return {};
        target = hit(w, h, room != nullptr, static_cast<int>(e.button.x), static_cast<int>(e.button.y));
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            pressed_ = target;
            if (target.id == Id::Row) {
                const auto cards = rows(directory);
                const size_t row = page_ * per_page + target.index;
                pressed_code_ = row < cards.size() ? cards[row]->room_code : std::string{};
            }
            return {};
        }
        auto down = pressed_;
        pressed_ = {};
        if (down.id != target.id || down.index != target.index)
            return {};
        focus_ = target.id;
    } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        if (room && scale({90, 430, 597, 186}, w, h)
                        .contains(static_cast<int>(e.wheel.mouse_x), static_cast<int>(e.wheel.mouse_y))) {
            if (e.wheel.y > 0)
                ++history_;
            else if (history_)
                --history_;
            return {};
        }
        target.id = e.wheel.y > 0 ? Id::Previous : Id::Next;
    } else if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_TEXT_INPUT) {
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)
            return back();
        std::string *field = room                   ? (focus_ == Id::Chat     ? &chat_
                                                       : focus_ == Id::Search ? &query_
                                                                              : nullptr)
                             : focus_ == Id::Server ? &server
                             : focus_ == Id::Title  ? &title_
                             : focus_ == Id::Code   ? &code_
                                                    : nullptr;
        if (!field)
            return {};
        if (e.type == SDL_EVENT_TEXT_INPUT || (e.key.key == SDLK_V && (e.key.mod & SDL_KMOD_CTRL))) {
            char *paste = e.type == SDL_EVENT_TEXT_INPUT ? nullptr : SDL_GetClipboardText();
            const char *text = paste ? paste : e.type == SDL_EVENT_TEXT_INPUT ? e.text.text : nullptr;
            const size_t limit = room ? net::kMaxChatChars : focus_ == Id::Title ? 40u : focus_ == Id::Code ? 64u : 256u;
            while (text && *text && field->size() < limit) {
                if (*text >= 32 && *text <= 126)
                    *field += *text;
                ++text;
            }
            SDL_free(paste);
            if (field == &query_)
                filter_maps();
            return {};
        }
        if (e.key.key == SDLK_BACKSPACE && !field->empty())
            field->pop_back();
        if (e.key.key == SDLK_A && (e.key.mod & SDL_KMOD_CTRL))
            field->clear();
        if (field == &query_) {
            filter_maps();
            return {};
        }
        if (e.key.key != SDLK_RETURN || e.key.repeat)
            return {};
        target.id = room ? Id::Send : focus_ == Id::Server ? Id::Refresh : focus_ == Id::Title ? Id::Create : Id::Join;
    } else
        return {};
    message_.clear();
    auto list = rows(directory);
    size_t count = room ? matches_.size() : list.size();
    if (target.id == Id::Previous) {
        if (page_)
            --page_;
        return {};
    }
    if (target.id == Id::Next) {
        if ((page_ + 1) * per_page < count)
            ++page_;
        return {};
    }
    const size_t i = page_ * per_page + target.index;
    Intent action{target.id, {}, target.index};
    switch (target.id) {
    case Id::Back:
        return back();
    case Id::Preview:
        demo(preview_ ? 0 : 1);
        return {};
    case Id::Filter:
        open_only_ = !open_only_;
        page_ = 0;
        return {};
    case Id::Visibility:
        locked = !locked;
        return {};
    case Id::Row:
        if (i >= list.size() || !joinable(*list[i]))
            return {};
        if (pressed_code_ != list[i]->room_code)
            return {};
        action.text = list[i]->room_code;
        if (preview_) {
            const Card selected = *list[i];
            demo(2);
            demo_room_.map_name = selected.map_file;
            demo_room_.room_title = selected.room_title;
            demo_room_.mode = selected.game_mode;
            return {};
        }
        break;
    case Id::Create:
        action.text = title_;
        break;
    case Id::Join:
        action.text = code_;
        break;
    case Id::Refresh:
        preview_ = 0;
        page_ = 0;
        break;
    case Id::Map:
        if (i >= matches_.size())
            return {};
        action.text = maps_[matches_[i]].file;
        break;
    case Id::Send:
        if (chat_.find_first_not_of(' ') == std::string::npos)
            return {};
        history_ = 0;
        action.text = chat_;
        focus_ = Id::Chat;
        break;
    case Id::Mode:
    case Id::Seat:
    case Id::Start:
    case Id::Copy:
        break;
    default:
        return {};
    }
    if (preview_) {
        net::PlanMsg plan;
        if (change(plan, demo_room_, action)) {
            demo_room_.map_name = plan.map_name;
            demo_room_.plan = plan.plan;
            demo_room_.mode = plan.mode;
        } else if (action.id == Id::Send) {
            if (demo_chat_.size() >= net::ChatLog::kMaxLines)
                demo_chat_.erase(demo_chat_.begin());
            demo_chat_.push_back({0, "Holly", chat_});
            sent();
        } else if (action.id == Id::Create || action.id == Id::Join) {
            demo(2);
            if (!title_.empty())
                demo_room_.room_title = title_;
        } else
            message_ = "Preview only. Return to the live directory to play.";
        return {};
    }
    return action;
}
void NativeLobby::draw(IRenderer &r, int w, int h, const Directory &dir, const net::RoomMsg *live,
                       const std::vector<net::ChatLine> &log, const std::string &code, const std::string &notice,
                       const std::string &root) {
    const auto *room = preview_room() ? &demo_room_ : live;
    const auto &lines = preview_room() ? demo_chat_ : log;
    const auto list = room ? std::vector<const Card *>{} : rows(dir);
    const auto count = room ? matches_.size() : list.size();
    page_ = std::min(page_, count ? (count - 1) / per_page : 0u);
    const auto controls = layout(w, h, room != nullptr);
    const Color gold{255, 211, 133, 255}, white{255, 247, 224, 255}, muted{197, 199, 180, 255}, mint{151, 247, 179, 255},
        rim{169, 128, 78, 255}, ink{15, 21, 21, 224};
    const Color teams[] = {{125, 229, 130, 255}, {255, 131, 108, 255}, {125, 198, 255, 255}, {207, 195, 226, 255}};
    const bool big = w >= 1650 && h >= 900;
    const Font body = big ? Font::Px20 : Font::Px14, small = big ? Font::Px18 : Font::Px12,
               heading = big ? Font::Px24 : Font::Px18;
    auto box = [&](int x, int y, int width, int height) { return scale({x, y, width, height}, w, h); };
    auto fill = [&](Rect b, Color c) { r.fill_rect(b.x, b.y, b.w, b.h, c); };
    auto edge = [&](Rect b, Color c) { r.draw_rect(b.x, b.y, b.w, b.h, c); };
    auto label = [&](Rect b, const std::string &s, Color c, Font f, bool center = false) {
        if (s.empty())
            return;
        const int x = b.x + (center ? std::max(0, (b.w - r.get_text_width(s, f)) / 2) : 0);
        const int y = b.y + (b.h - font_cell_height(f)) / 2;
        r.draw_text_squeezed(s, x + 1, y + 2, {0, 0, 0, 185}, f, b.w);
        r.draw_text_squeezed(s, x, y, c, f, b.w);
    };
    auto plate = [&](Rect b, bool wood = false) {
        fill(b.moved(3, 5), {0, 0, 0, 135});
        fill(b, wood ? Color{100, 50, 19, 255} : ink);
        backyard::surface(r, b);
        edge(b, rim);
        r.fill_rect(b.x + 2, b.y + 2, b.w - 4, 1, {255, 229, 147, 109});
    };
    auto panel = [&](int x, int width, const std::string &title) {
        auto b = box(x, 152, width, 464);
        plate(b);
        auto rail = box(x, 152, width, 52);
        plate(rail, true);
        backyard::stud(r, rail.x + 11, rail.y + rail.h / 2, 12);
        label(box(x + 27, 152, width - 45, 52), title, white, heading);
        for (int sx : {b.x + 9, b.right() - 9})
            backyard::stud(r, sx, b.bottom() - 10, 10);
    };
    auto button = [&](const Widget &a, const std::string &s, bool primary = false) {
        Rect b = a.box;
        plate(b, true);
        if (primary)
            fill(b, {19, 90, 61, 185});
        if (pressed_.id == a.id && pressed_.index == a.index)
            fill(b, {0, 0, 0, 86});
        else if (hover_.id == a.id && hover_.index == a.index)
            fill(b, {255, 219, 145, 55});
        edge(b, primary ? mint : rim);
        label(b, s, primary ? white : gold, body, true);
    };
    auto field = [&](const Widget &a, std::string s, const std::string &hint) {
        const bool active = focus_ == a.id;
        fill(a.box, ink);
        edge(a.box, active ? gold : rim);
        Rect b = a.box;
        b.x += 9;
        b.w -= 18;
        if (active)
            s += "|";
        if (s.size() > 50)
            s = s.substr(s.size() - 50);
        label(b, s.empty() ? hint : s, s.empty() ? muted : white, small);
    };
    fill({0, 0, w, h}, {7, 12, 14, 56});
    fill(box(90, 58, 1100, 77), {10, 17, 17, 197});
    fill(box(90, 58, 5, 77), gold);
    label(box(112, 63, 708, 23),
          preview_ ? "MULTIPLAYER    /    OFFLINE PREVIEW"
          : room   ? "MULTIPLAYER    /    STAGING"
                   : "MULTIPLAYER    /    ONLINE",
          gold, small);
    label(box(111, 84, 735, 44), room ? (room->room_title.empty() ? "Match room" : room->room_title) : "Room browser", white,
          big ? Font::Px35 : Font::Px27);
    const std::string pages = std::to_string(page_ + 1) + " / " + std::to_string(std::max<size_t>(1, (count + 4) / 5));
    if (!room) {
        panel(90, 750, "Available rooms");
        panel(862, 328, "Connection");
        label(box(118, 204, 186, 33), "ROOM  /  HOST", gold, small);
        label(box(304, 204, 138, 33), "MAP", gold, small);
        label(box(448, 204, 102, 33), "MODE", gold, small);
        label(box(556, 204, 102, 33), "SEATS", gold, small);
        label(box(670, 204, 139, 33), "STATUS", gold, small);
        label(box(114, 565, 500, 34), std::to_string(count) + " rooms     /     Page " + pages, muted, body);
        if (!count)
            label(box(115, 326, 700, 68),
                  dir.loading ? "Checking the directory..." : "No rooms here. Create one or try the preview.", white, body,
                  true);
        label(box(877, 204, 290, 27), "SERVER URL  /  DIRECT IP", gold, small);
        label(box(877, 275, 290, 29), "ROOM CODE", gold, small);
        plate(box(862, 360, 328, 45), true);
        label(box(883, 360, 280, 45), "Host a match", white, heading);
        label(box(876, 522, 300, 30), preview_ ? "Sample rooms only" : "Explore without connecting", muted, small, true);
    } else {
        panel(90, 597, "Colony roster");
        panel(709, 481, "Map picker");
        if (!count)
            label(box(725, 290, 450, 45), "No matching maps", muted, body, true);
        plate(box(90, 430, 597, 38), true);
        label(box(112, 430, 480, 38), "Lobby chat", white, heading);
        history_ = std::min(history_, lines.size() > 3 ? lines.size() - 3 : 0u);
        const size_t n = std::min<size_t>(3, lines.size());
        for (size_t j = 0; j < n; ++j) {
            auto &line = lines[lines.size() - history_ - n + j];
            label(box(114, 472 + static_cast<int>(j) * 28, 547, 28), format(line), line.notice() ? gold : teams[line.seat],
                  body);
        }
        label(box(726, 509, 335, 33), "Selected    /    " + room->map_name, gold, small);
        label(box(1065, 509, 110, 33), pages, muted, small, true);
    }
    for (auto &a : controls) {
        auto b = a.box;
        const bool hot = hover_.id == a.id && hover_.index == a.index;
        const size_t i = page_ * per_page + a.index;
        switch (a.id) {
        case Id::Back:
            button(a, room ? "Leave room" : "Back");
            break;
        case Id::Copy:
            button(a, "Code   " + (preview_room() ? "room-1" : code));
            break;
        case Id::Search:
            field(a, query_, "Find map...");
            break;
        case Id::Server:
            field(a, preview_ ? "Offline preview" : server, "Server address");
            break;
        case Id::Title:
            field(a, title_, "Room name");
            break;
        case Id::Code:
            field(a, code_, "Enter a code");
            break;
        case Id::Chat:
            field(a, chat_, "Write a message...");
            break;
        case Id::Refresh:
            button(a, "Refresh");
            break;
        case Id::Filter:
            button(a, open_only_ ? "Joinable only" : "All rooms");
            break;
        case Id::Join:
            button(a, "Join", true);
            break;
        case Id::Create:
            button(a, "Create room", true);
            break;
        case Id::Visibility:
            button(a, locked ? "Private" : "Public");
            break;
        case Id::Preview:
            button(a, preview_ ? "Live directory" : "Preview rooms");
            break;
        case Id::Previous:
            button(a, "Prev");
            break;
        case Id::Next:
            button(a, "Next");
            break;
        case Id::Send:
            button(a, "Send", true);
            break;
        case Id::Row: {
            if (i >= list.size())
                break;
            auto &c = *list[i];
            int y = 237 + static_cast<int>(a.index) * 62;
            bool priv = c.kind == ui_3d::LobbyCardKind::LockedPrivate;
            bool playing = c.kind == ui_3d::LobbyCardKind::LiveMatch;
            bool open = joinable(c);
            fill(b, hot && open ? Color{68, 86, 66, 235} : ink);
            edge(b, hot && open ? gold : Color{121, 112, 83, 172});
            fill(box(104, y, 3, 56), open ? mint : rim);
            label(box(118, y + 3, 174, 26),
                  priv                   ? "Private room"
                  : c.room_title.empty() ? "Room " + std::to_string(c.slot_number)
                                         : c.room_title,
                  white, body);
            label(box(118, y + 27, 174, 24), priv ? "Code required" : playing ? "In progress" : c.host_name, muted, small);
            label(box(304, y, 136, 56), priv ? "Hidden" : c.map_file, white, small);
            label(box(448, y, 102, 56), c.game_mode ? "187 kills" : "High score", muted, body);
            label(box(556, y + 4, 100, 25), std::to_string(c.people) + " / " + std::to_string(c.capacity), white, body);
            label(box(556, y + 27, 100, 25), std::to_string(c.bots) + " bots", muted, small);
            label(box(669, y, 70, 56),
                  open      ? "Open"
                  : priv    ? "Locked"
                  : playing ? "Live"
                            : "Full",
                  open ? mint : gold, small);
            if (open)
                button({Id::Row, box(743, y + 10, 72, 36), a.index}, "Join", true);
            break;
        }
        case Id::Map: {
            if (i >= matches_.size())
                break;
            auto &m = maps_[matches_[i]];
            bool chosen = upper(room->map_name) == upper(m.file);
            int y = 209 + static_cast<int>(a.index) * 47;
            fill(b, chosen ? Color{47, 93, 65, 238} : ink);
            edge(b, chosen ? mint : hot ? gold : rim);
            label(box(737, y, 284, 42), m.file, chosen ? mint : white, body);
            Rect badge = box(1040, y + 8, 123, 26);
            fill(badge, {69, 47, 24, 224});
            edge(badge, rim);
            label(badge, m.badge, gold, small, true);
            break;
        }
        case Id::Seat: {
            const size_t s = a.index;
            const auto seat = static_cast<uint8_t>(s);
            const char *names[] = {"Green", "Red", "Blue", "Black"};
            const char *icons[] = {"worker_green_l", "combat_red_r", "swimmer_blue_r", "bomber_black_r"};
            const char *choices[] = {"Open seat", "Bot  /  Easy", "Bot  /  Medium", "Bot  /  Hard", "Closed"};
            int y = 209 + static_cast<int>(s) * 54;
            bool person = human(*room, s);
            bool bot = !person && net::plan_fill_level(room->plan[s]) != net::FillLevel::None;
            bool ready = bot || room->seat_ready(seat) || room->seat_in_game(seat);
            fill(b, ink);
            edge(b, hot ? gold : rim);
            fill(box(104, y, 5, 49), teams[s]);
            Rect art = box(113, y + 1, 47, 47);
            r.draw_png_file(root + "assets/ui_3d/lobby_art/ant_" + icons[s] + ".png", art.x, art.y, art.w, art.h);
            label(box(168, y, 95, 49), names[s], teams[s], body);
            label(box(269, y, 246, 49),
                  person
                      ? room->slots[s].name + (s == room->you ? "  (you)" : "")
                      : std::string(choices[static_cast<size_t>(room->plan[s])]) + (room->leader == room->you ? "   >" : ""),
                  white, body);
            Rect pill = box(535, y + 10, 125, 29);
            bool host = s == room->leader;
            const Color accent = host ? gold : ready ? mint : muted;
            const Color enamel = host ? Color{89, 61, 29, 255} : ready ? Color{26, 77, 52, 255} : Color{44, 48, 48, 255};
            const int radius = pill.h / 2;
            for (int scan = 0; scan < pill.h; ++scan) {
                const int dy = radius - std::min(scan, pill.h - 1 - scan);
                const int inset = radius - static_cast<int>(std::sqrt(radius * radius - dy * dy));
                r.fill_rect(pill.x + inset, pill.y + scan, pill.w - 2 * inset, 1, accent);
                if (scan > 0 && scan < pill.h - 1)
                    r.fill_rect(pill.x + inset + 1, pill.y + scan, pill.w - 2 * inset - 2, 1, enamel);
            }
            if (ready && !host) {
                auto check = box(552, y + 9, 15, 10);
                for (int step = 0; step < check.w; ++step) {
                    int rise = std::abs(step - check.w / 3);
                    r.fill_rect(check.x + step, check.bottom() + check.h / 2 - rise, 2, 3, mint);
                }
                pill.x += check.w / 2;
            }
            label(pill,
                  host                                     ? "HOST"
                  : ready                                  ? "READY"
                  : person                                 ? "WAITING"
                  : room->plan[s] == net::PlanKind::Nobody ? "CLOSED"
                                                           : "OPEN",
                  host    ? gold
                  : ready ? mint
                          : muted,
                  small, true);
            break;
        }
        case Id::Mode:
            button(a, room->mode ? "Mode     /     187 kills" : "Mode     /     Highest score");
            break;
        case Id::Start:
            button(a,
                   room->starting()                ? "Starting..."
                   : room->leader == room->you     ? "Start match"
                   : room->seat_in_game(room->you) ? "Ready to play"
                   : room->seat_ready(room->you)   ? "Cancel ready"
                                                   : "Ready up",
                   true);
            break;
        default:
            break;
        }
    }
    std::string status = message_.empty() ? notice : message_;
    if (status.empty() && !preview_ && !room && !dir.error_text.empty())
        status = "Offline   /   Directory unavailable. Check the server or preview rooms.";
    if (!status.empty()) {
        fill(box(90, 626, 1100, 36), ink);
        label(box(105, 626, 1070, 36), status, gold, body);
    }
}
bool Application::native_room() const noexcept {
    return menu_enabled_ && state_ == AppState::MapSelect && net_ && net_->room().lobby() &&
           net_->phase() == net::NetGame::Phase::Room;
}
void Application::render_native_lobby() {
    const bool staging = native_room();
    static const std::vector<net::ChatLine> empty;
    native_lobby_.draw(*renderer_, picture_.w, picture_.h, online_lobbies_3d_.directory(), staging ? &net_->room() : nullptr,
                       staging ? net_->pregame_chat() : empty, current_room_code_, online_lobbies_3d_.status_notice(),
                       config_.data_root);
}
void Application::handle_native_lobby(const SDL_Event &event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION)
        note_pointer(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
    const bool staging = native_room();
    auto act = native_lobby_.input(event, picture_.w, picture_.h, online_lobbies_3d_.directory(),
                                   staging ? &net_->room() : nullptr);
    if (act.id == Id::None)
        return;
    auto notice = [&](const std::string &text) { online_lobbies_3d_.set_status_notice(text); };
    notice({});
    if (act.id == Id::Back) {
        if (staging) {
            return_to_start_menu({});
            enter_online_lobbies();
        } else {
            abort_menu_connection();
            enter_start_menu();
        }
        return;
    }
    if (staging) {
        const auto &room = net_->room();
        net::PlanMsg plan;
        if (NativeLobby::change(plan, room, act)) {
            if (!net_->request_plan(plan))
                notice("Could not update the room. Try again shortly.");
        } else if (act.id == Id::Seat && act.index < 4 && net_->is_leader() && human(room, act.index)) {
            if (!net_->request_move_seat(static_cast<uint8_t>(act.index)))
                notice("Seat move pending. Try again shortly.");
        } else if (act.id == Id::Send) {
            if (net_->chat(act.text))
                native_lobby_.sent();
            else
                notice("Chat unavailable. Try again shortly.");
        } else if (act.id == Id::Copy) {
            if (SDL_SetClipboardText(current_room_code_.c_str()))
                notice("Room code copied.");
        } else if (act.id == Id::Start) {
            if (net_->is_leader()) {
                if (!net_->everyone_ready())
                    notice("Waiting for the other colonies to ready up.");
                else if (!net_->request_start())
                    notice("Add another player or bot before starting.");
            } else if (!room.seat_in_game(room.you) && !net_->request_ready(!room.seat_ready(room.you)))
                notice("Could not change ready status.");
        } else
            notice("Only the host can edit empty seats and match settings.");
        return;
    }
    if (menu_conn_.stage != MenuConnection::Stage::None) {
        notice("Connecting... Press Escape to cancel.");
        return;
    }
    ServerAddress next;
    std::string why;
    if (!parse_server(native_lobby_.server, next, why) || !is_server_allowed_in_build(next)) {
        notice(why.empty() ? "This server is unavailable in this build." : why);
        return;
    }
    if (!(next == start_menu_.server())) {
        start_menu_.set_server(next);
        online_lobbies_3d_.set_directory({});
#if !defined(__EMSCRIPTEN__)
        lobby_directory_.stop();
        last_dir_gen_ = 0;
        last_dir_loading_ = false;
        const bool direct = next.tcp && !net::is_strict_dev_loopback(next.host) && config_.map_server_url.empty();
        if (direct || !lobby_directory_.start(online_services_base_url()))
            notice("No directory for this address. Join with a room code.");
#endif
        if (act.id == Id::Row)
            return;
    }
    using Kind = ui_3d::OnlineLobbiesActionKind;
    if (act.id == Id::Refresh) {
        if (lobby_directory_.running())
            lobby_directory_.refresh_now();
        else
            notice("Directory offline. Try a room code or preview rooms.");
    } else if (act.id == Id::Create)
        apply_online_lobbies_action(
            {Kind::HostNextAvailable, act.text, online_lobbies_3d_.directory().next_host_slot, native_lobby_.locked});
    else if (act.id == Id::Join && next.tcp && act.text.empty()) {
        set_fill_bots(net::FillLevel::None);
        set_start_teams(LocalTeams{});
        begin_lobby_join({}, effective_online_player_name(start_menu_.name()));
    } else if (act.id == Id::Join || act.id == Id::Row)
        apply_online_lobbies_action({Kind::JoinWithCode, act.text, 0, false});
}
} // namespace ants::app
