#pragma once
#include <unordered_set>
#include "ants_app/online_lobbies_3d.hpp"
#include "ants_net/lobby.hpp"

namespace ants::app {
class NativeLobby {
  public:
    enum class Id {
        None,
        Back,
        Server,
        Refresh,
        Title,
        Visibility,
        Create,
        Code,
        Join,
        Filter,
        Previous,
        Next,
        Preview,
        Row,
        Seat,
        Mode,
        Map,
        Search,
        Chat,
        Send,
        Start,
        Copy
    };
    struct Widget {
        Id id{};
        LayoutRect box;
        size_t index{};
    };
    struct Map {
        std::string file, badge;
    };
    struct Intent {
        Id id{};
        std::string text;
        size_t index{};
    };
    using Directory = ui_3d::LobbyDirectoryView;
    using Card = ui_3d::LobbyCardView;
    static std::vector<Widget> layout(int w, int h, bool staging);
    static Widget hit(int w, int h, bool staging, int x, int y);
    static std::vector<Map> discover(const std::vector<std::string> &dirs);
    static bool joinable(const Card &card);
    static std::string format(const net::ChatLine &line);
    static bool change(net::PlanMsg &plan, const net::RoomMsg &room, const Intent &intent);
    void enter(std::string address, const std::vector<std::string> &dirs, int preview);
    void stage();
    void add_map(const std::string &file, bool elevated = false);
    Intent input(const SDL_Event &event, int w, int h, const Directory &directory, const net::RoomMsg *room);
    void draw(IRenderer &r, int w, int h, const Directory &directory, const net::RoomMsg *room,
              const std::vector<net::ChatLine> &chat, const std::string &code, const std::string &notice,
              const std::string &root);
    std::string server;
    bool locked{};
    bool preview_room() const { return preview_ == 2; }
    void sent() { chat_.clear(); }

  private:
    void demo(int screen);
    std::vector<const Card *> rows(const Directory &directory) const;
    int preview_{};
    Directory demo_directory_;
    net::RoomMsg demo_room_;
    std::vector<net::ChatLine> demo_chat_;
    void filter_maps();
    std::unordered_set<std::string> known_;
    std::vector<Map> maps_;
    std::vector<size_t> matches_;
    std::string query_, pressed_code_;
    size_t history_{};
    Id focus_{};
    Widget hover_{}, pressed_{};
    std::string title_, code_, chat_, message_;
    size_t page_{};
    bool open_only_{};
};
} // namespace ants::app
