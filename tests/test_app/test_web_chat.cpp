// A phone's keyboard for the match's chat box (Application::web_chat_*, src/ants_app/application_touch.cpp; the page's side is tests/scripts/test_web_chat.py):
//   * the box is where the HUD draws it (the log and the input box, 143 px wide), in the canvas's pixels, in every layout; it takes text only in a match, with chat on and no dialog open;
//   * what the page types lands in the game's own chat line (printable ASCII, at most 100 characters), Backspace and clear edit it, and what is not text is refused;
//   * Enter is a key press through the event queue: the line is sent and the box empties, exactly as for a keyboard (the HUD's rules: nothing when the box is empty);
//   * a dialog or the option "Participate In Chat" off closes the box to all of it, and a typed line stays what it was.
//   * the catch-up screen and the results refuse text too (the recording's clause is pinned in test_replay_app, RA7.1);
// Usage: test_web_chat. Exit code 0 when every check passes.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "zoom_scene.hpp"

#include "ants_app/application.hpp"
#include "ants_app/hud.hpp"

using namespace ants;
using namespace ants::app;
using namespace zoomtest;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
    }
}

void type(Application& app, const std::string& text) {
    for (const char c : text) app.web_chat_do(1, static_cast<unsigned char>(c));
}

bool log_has(Application& app, const std::string& text) {
    for (const std::string& line : app.hud().get_chat_log()) {
        if (line.find(text) != std::string::npos) return true;
    }
    return false;
}

void test_box() {
    std::printf("[box] where a tap opens the keyboard\n");
    for (const Aspect aspect : {Aspect::Wide16x9, Aspect::Classic4x3}) {
        AppRig rig(aspect, 1.0f, false, std::string(), true, true);
        check(rig.ok, "the match is up");
        if (!rig.ok) continue;
        Application& app = rig.app;
        const LayoutRect box = app.web_chat_box();
        const LayoutRect log = app.layout().chat_view();
        check(app.web_chat_available(), "a match with chat on takes text");
        check(box.x == app.picture().x + app.layout().right(479) && box.w == 143, "the box starts at the input box's left edge (479 right-anchored) and is 143 wide");
        check(box.y == app.picture().y + log.y, "it starts at the top of the chat log");
        check(box.bottom() == app.picture().y + app.layout().bottom(437), "it ends below the input box (437, bottom-anchored)");
        check(box.x >= 0 && box.right() <= app.canvas().width && box.bottom() <= app.canvas().height, "it is inside the canvas");
        check(box.contains(box.x + 70, box.bottom() - 8), "the input box itself is inside it");
    }
}

void test_typing() {
    std::printf("[typing] the page's characters land in the game's chat line\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    type(app, "Rush the base!");
    check(app.hud().get_chat_input() == "Rush the base!", "characters are added to the line");
    check(app.web_chat_do(2, 0) && app.hud().get_chat_input() == "Rush the base", "Backspace takes one off");
    check(!app.web_chat_do(1, 7) && !app.web_chat_do(1, 127) && !app.web_chat_do(1, 233) && !app.web_chat_do(1, 0x1F600) && app.hud().get_chat_input() == "Rush the base", "control codes and non-ASCII are refused");
    check(!app.web_chat_do(9, 0), "an operation that does not exist does nothing");
    check(app.web_chat_do(0, 0) && app.hud().get_chat_input().empty(), "clear empties it");
    check(app.web_chat_do(2, 0) && app.hud().get_chat_input().empty(), "Backspace on an empty line is nothing");
    type(app, std::string(130, 'x'));
    check(app.hud().get_chat_input().size() == HUD::kChatInputMax, "the line holds 100 characters, as the HUD's");
}

void test_enter() {
    std::printf("[enter] Enter sends the line as a keyboard's does\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    const size_t before = app.hud().get_chat_log().size();
    app.web_chat_do(3, 0);
    app.run_frame_with_delta(0.016f);
    check(app.hud().get_chat_log().size() == before, "Enter on an empty line sends nothing (the chat log has the same lines)");
    type(app, "Rush the base!");
    check(app.web_chat_do(3, 0), "Enter is taken");
    check(app.hud().get_chat_input() == "Rush the base!", "the line is sent by the frame that reads the key, not at once");
    app.run_frame_with_delta(0.016f);
    check(app.hud().get_chat_input().empty(), "the frame sent it and emptied the box");
    check(log_has(app, "Rush the base!"), "the line is in the chat log");
}

void test_closed() {
    std::printf("[closed] a dialog or chat off closes the box\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    type(app, "kept");
    app.hud().open_quit_dialog();
    check(!app.web_chat_available(), "not while the quit dialog is open");
    check(!app.web_chat_do(1, 'a') && !app.web_chat_do(2, 0) && !app.web_chat_do(0, 0) && !app.web_chat_do(3, 0), "nothing is taken then");
    check(app.hud().get_chat_input() == "kept", "and the line is as it was");
    app.hud().close_quit_dialog();
    check(app.web_chat_available(), "it is back when the dialog closes");
    app.hud().options().chat = false;
    check(!app.web_chat_available() && !app.web_chat_do(1, 'a'), "not with Participate In Chat off");
    app.hud().options().chat = true;
    check(app.web_chat_available() && app.hud().get_chat_input() == "kept", "the box is back with chat on, and the line is as it was");
}

void test_other_refusals() {
    std::printf("[refused] the catch-up screen and the results close the box\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    check(app.web_chat_available(), "(it takes text first)");
    app.force_catch_up_screen_for_test(true);
    check(!app.web_chat_available() && !app.web_chat_do(1, 'a') && app.hud().get_chat_input().empty(), "not on the catch-up screen of a network match");
    app.force_catch_up_screen_for_test(false);
    check(app.web_chat_available(), "it is back when the catch-up screen goes");
    app.scorecard().show(app.sim().get_world_state().match_result, 0);
    check(app.scorecard().is_open() && !app.web_chat_available() && !app.web_chat_do(1, 'a') && app.hud().get_chat_input().empty(), "not while the results are open");
}

void test_not_a_match() {
    std::printf("[screens] the setup screen has no chat box of the match\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), false, true);
    check(rig.ok, "the setup screen is up");
    if (!rig.ok) return;
    check(!rig.app.web_chat_available() && !rig.app.web_chat_can_open() && !rig.app.web_chat_do(1, 'a') && !rig.app.web_chat_do(4, 0), "no text goes anywhere");
}

void test_modern_3d_one_tap_and_touch_ui() {
    std::printf("[3d mobile] 1-tap open/close and touch/virtual-pad HUD hints\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    app.hud().set_modern_3d_hud(true);

    // 3D mode starts with chat input collapsed: desktop typing gate stays false, mobile can-open probe is true.
    check(!app.hud().hud_3d().chat_input_open(), "3D chat input starts closed");
    check(!app.web_chat_available(), "3D web_chat_available stays false while input is closed");
    check(app.web_chat_can_open(), "3D web_chat_can_open is true while playing with chat enabled");
    check(!app.web_chat_do(1, 'a'), "typing is refused until chat input opens");

    // Operation 4 opens 3D chat input immediately for 1-tap mobile chat.
    check(app.web_chat_do(4, 0), "web_chat_do(4) opens 3D chat input");
    check(app.hud().hud_3d().chat_input_open() && app.web_chat_available(), "3D chat input is open and takes text");

    // Operation 5 closes 3D chat input cleanly when keyboard dismisses without sending.
    check(app.web_chat_do(5, 0) && !app.hud().hud_3d().chat_input_open() && !app.web_chat_available() && app.web_chat_can_open(), "web_chat_do(5) closes 3D chat input");

    // Re-open, type, and send via queued Enter (operation 3).
    check(app.web_chat_do(4, 0) && app.web_chat_available(), "re-opening 3D chat succeeds");
    type(app, "gg");
    check(app.hud().get_chat_input() == "gg", "typed text lands in 3D chat line");
    check(app.web_chat_do(3, 0), "Enter queues send");
    app.run_frame_with_delta(0.016f);
    // Headless dummy video driver renders in 2D and resets modern_3d_hud during render(); re-enable for post-send 3D checks.
    app.hud().set_modern_3d_hud(true);
    check(app.hud().get_chat_input().empty() && log_has(app, "gg"), "Enter sends message into 3D chat log");
    check(!app.hud().hud_3d().chat_input_open() && !app.web_chat_available() && app.web_chat_can_open(), "3D chat closes after send while remaining openable");

    // Modal, chat-off, catch-up, and scorecard block web_chat_can_open and web_chat_do(4).
    app.hud().open_quit_dialog();
    check(!app.web_chat_can_open() && !app.web_chat_do(4, 0), "quit dialog blocks mobile chat open");
    app.hud().close_quit_dialog();
    app.hud().options().chat = false;
    check(!app.web_chat_can_open() && !app.web_chat_do(4, 0), "chat-off blocks mobile chat open");
    app.hud().options().chat = true;
    app.force_catch_up_screen_for_test(true);
    check(!app.web_chat_can_open() && !app.web_chat_do(4, 0), "catch-up screen blocks mobile chat open");
    app.force_catch_up_screen_for_test(false);
    check(app.web_chat_can_open(), "mobile chat is openable again once blockers clear");

    // Touch / virtual-gamepad HUD hints forward cleanly through Application -> HUD -> Hud3D.
    app.set_touch_ui(true, false);
    check(app.hud().hud_3d().touch_ui() && !app.hud().hud_3d().virtual_pad(), "touch_ui forwarded without virtual_pad");
    app.set_touch_ui(true, true);
    check(app.hud().hud_3d().touch_ui() && app.hud().hud_3d().virtual_pad(), "virtual_pad forwarded to Hud3D");
    app.set_touch_ui(false, false);
    check(!app.hud().hud_3d().touch_ui() && !app.hud().hud_3d().virtual_pad(), "touch_ui clears cleanly");

    app.scorecard().show(app.sim().get_world_state().match_result, 0);
    check(!app.web_chat_can_open() && !app.web_chat_do(4, 0), "scorecard blocks mobile chat open");
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    SDL_setenv_unsafe("SDL_VIDEO_DRIVER", "dummy", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    test_box();
    test_typing();
    test_enter();
    test_closed();
    test_other_refusals();
    test_not_a_match();
    test_modern_3d_one_tap_and_touch_ui();
    std::printf("\nweb chat: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
