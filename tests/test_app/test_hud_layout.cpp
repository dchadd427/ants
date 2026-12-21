// HUD layout tests: the real HUD drives a recording IRenderer, and the emitted draw calls are checked against the
// coordinates and rules of the original (Ants.exe) - no pixels, no SDL video needed.
#include "hud_layout_fixtures.hpp"

static void test_hill_order_visibility(const assets::AssetArchive& arc) {
    sim::WorldState world;
    world.width = world.height = 32;
    world.anthills.emplace_back().team_id = 0;
    world.ants.emplace_back().id = 1;
    world.ants.back().player_id = 0;
    world.hill_orders[0].rally = {9, 8};
    world.hill_orders[0].queue = {6, 4};
    for (bool modern : {false, true}) {
        HUD hud;
        hud.init(0);
        hud.set_modern_3d_hud(modern);
        ViewportCamera camera;
        auto expect_orders = [&](bool visible, const char* selection) {
            RecordingRenderer rr(arc);
            hud.render(rr, arc, world, camera);
            bool flag = false, dots = false, queue = false;
            for (const auto& fill : rr.fills) {
                if (fill.w == 13 && fill.h == 9 && fill.color.a == 220) flag = true;
                if (fill.w == 2 && fill.h == 2 && fill.color.a == 160) dots = true;
                if (fill.w == 21 && fill.h == 19 && fill.color.a == 220) queue = true;
            }
            const std::string label = std::string(modern ? "3D " : "2D ") + selection;
            check(flag == visible, label + " rally flag");
            check(dots == visible, label + " dotted line");
            check(queue == visible, label + " queue marker");
            for (const char* name : {"Rally Point", "Base Queue"}) {
                bool found = false;
                for (const auto& draw : rr.texts) if (draw.text == name) found = true;
                check(found == visible, label + " " + name + " button");
            }
        };
        hud.select_base(0);
        expect_orders(true, "own hill");
        hud.clear_selection();
        expect_orders(false, "deselected");
        hud.select_base(0);
        hud.select_ant(1);
        expect_orders(false, "ant");
        hud.select_base(1);
        expect_orders(false, "other hill");
        hud.select_base(0);
        expect_orders(true, "reselected hill");
    }
}

int main(int argc, char* argv[]) {
    // SDL's headers rename main to SDL_main (SDL2main on Windows calls it): the signature must be this one, or the linker finds no SDL_main (the build guard in CMakeLists.txt checks it)
    (void)argc;
    (void)argv;
    assets::AssetArchive arc;
    if (!arc.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin")) {
        std::fprintf(stderr, "cannot load ants.chd\n");
        return 2;
    }
    test_clock_digits(arc);
    test_score_digits(arc);
    test_score_boxes(arc);
    test_home_panel(arc);
    test_hill_order_visibility(arc);
    test_ally_pedestal(arc);
    test_rubber_band(arc);
    test_screens(arc);
    test_room_screen(arc);
    test_leader_screen(arc);
    test_held_keys_on_original_screens();
    test_button_zones(arc);
    test_latency_corner(arc);
    test_net_overlay();
    test_connections_overlay(arc);
    test_more_button_zones();
    test_corner_without_the_frame_rate();
    test_pedestal_chains(arc);
    test_pedestal_timeline(arc);
    test_minimap(arc);
    test_minimap_dots(arc);
    test_chat_log(arc);
    test_static_shell(arc);
    test_cursor_rules(arc);
    test_button_states(arc);
    test_text_sizes(arc);
    test_results_screen(arc);
    test_label_wrap();
    test_countdown_card(arc);
    test_countdown_card_geometry();
    test_countdown_classic_pings(arc);
    test_countdown_look_around();
    test_alliance_dialog_layout(arc);
    test_alliance_answers(arc);
    std::printf("\nhud layout: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
