"""Which of the "break the code on purpose" classes of the python tests have to run in CI (not a test file; read by tests/scripts/run_python_tests.py --breaks-since, held by
tests/scripts/test_break_checks.py). Such a class (its name says it: BREAK_NAME) changes a copy of a file on purpose, in many places, one at a time, and asserts that its checks fail. Its result
changes only when a file that it reads changes, so CI runs it only when one did: MAP names, for each class, the files that it checks, its own test file and its lists of mutants.

It fails safe: a class that is not in MAP runs; with no base, a base that git cannot find, a failed or an empty diff, every class runs (a manual run of CI has no base); a change of
MACHINERY, which chooses and runs the checks and is the machine that they run on, runs every one. A plain ./run_tests.sh (no --breaks-since) runs them all. Nothing runs them all by itself from time to
time: what changes on the machine without a change of a file (the packages that a job installs with apt-get) is seen by a run by hand.

Pattern syntax: `**` any depth, `*` any run of characters but `/`, `?` one character.
"""
import os
import re
import subprocess

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def glob_to_regex(pat):
    out = []
    i = 0
    while i < len(pat):
        c = pat[i]
        if c == "*":
            if pat.startswith("**", i):
                out.append(".*")
                i += 2
                continue
            out.append("[^/]*")
        elif c == "?":
            out.append("[^/]")
        else:
            out.append(re.escape(c))
        i += 1
    return re.compile("^" + "".join(out) + "$")


BREAK_NAME = re.compile(r"Mutant|NotVacuous")

MACHINERY = (".github/workflows/**", "tests/scripts/break_checks.py", "tests/scripts/run_python_tests.py", "tests/scripts/costs_private.py", "tests/scripts/mutant_shard.py",
             "tests/scripts/mutant_specs.py", "tests/scripts/private_files.py")

# The pages of the site and of the game, as the checks of the site copy and read them
PAGES = ("web/*.html", "web/*.js", "web/*.css", "web/front/*.js", "web/front/*.css", "web/site/*")
# What the checks of the site run on and read besides the pages: the fake browser and its stand-ins, the byte budgets, the lists of what the image carries
RIG = ("tests/scripts/quiet_time.js", "tests/scripts/fake_hub.js", "tests/scripts/fake_media.js", "tests/scripts/mini_websocket.js",
       "tools/size_limits*.py", "Dockerfile", "scripts/build_web.sh", "scripts/build_site.sh")
MAPMAKER_NODE = ("tests/scripts/web_mapmaker_bail.js", "tests/scripts/web_mapmaker_fake_dom.js", "tests/scripts/web_mapmaker_extended.js", "tests/scripts/quiet_time.js")
# The byte budgets that the module of a class reads; and what test_web_wake_lock loads, for the modules that take their helpers from it
SIZES = ("tools/size_limits*.py",)
WAKE_LOCK_HELPERS = ("tests/scripts/test_web_wake_lock.py", "tools/web_without_docker.py") + SIZES
# What the checks of the pages in a real browser load (they skip where there is none)
BROWSER_RIG = ("tests/scripts/browser_process.py", "tests/scripts/devtools_client.py", "tests/scripts/quick_http.py", "tests/scripts/web_aspect_check.py")


def lobby_net(data):
    """the inputs of one of the four classes of test_web_lobby_net (they copy the same files)"""
    return ("tests/scripts/test_web_lobby_net.py", "tests/data/%s*mutants.json" % data, "tests/data/lobby_budget*mutants.json", "tests/scripts/web_lobby_*",
            "tests/data/lobby_messages.txt", "include/ants_net/flood.hpp") + PAGES + RIG


GAME_MENU = ("tests/scripts/test_web_game_menu.py", "tests/data/game_menu*mutants.json", "web/shell.html", "web/player_boot.js", "web/player_viewport.js",
             "web/game_menu.*", "web/shapes.js", "web/shape_picker.js", "tests/scripts/web_game_menu_check.js", "tests/data/game_menu_*.json")

MAP = {
    "test_bot_names.TheMutants": ("tests/scripts/test_bot_names.py", "web/front/bot_names.js", "tests/scripts/web_bot_names_check.js", "tools/bot_names.txt", "tools/gen_bot_names.py",
                                  "tests/data/bot_names_golden.txt", "tests/data/bot_label_cases.tsv"),
    "test_web_admin.TheChecksAreNotVacuous": ("tests/scripts/test_web_admin.py", "tests/scripts/web_admin_check.js", "tests/scripts/quiet_time.js",
                                              "tests/scripts/web_analytics_fixture.js", "tests/scripts/web_mapmaker_fake_dom.js",
                                              "web/admin.css", "web/admin_page.js", "web/admin_bots.js", "web/admin_rooms.js", "web/admin_analytics.js", "web/admin_map_pick.js", "web/local_time.js"),
    "test_web_analytics.TheChecksAreNotVacuous": ("tests/scripts/test_web_analytics.py", "tests/data/web_analytics*mutants.json", "web/analytics.js", "web/admin_analytics.js",
                                                  "web/local_time.js", "tests/scripts/web_analytics_check.js", "tests/scripts/web_admin_analytics_check.js", "tests/scripts/site_pages.py",
                                                  "tools/changelog_to_html.py", "tools/public_changelog.py") + SIZES + MAPMAKER_NODE,
    "test_web_edge.TheMouseSettingMutants": ("tests/scripts/test_web_edge.py", "tests/data/pointer_lock*mutants.json", "web/shell.html", "web/player_boot.js", "web/player_viewport.js",
                                             "web/shapes.js", "web/front/name_letters.js", "tests/scripts/web_edge_check.js", "tests/scripts/web_menu_handover_check.js"),
    "test_web_game_menu.TheMutants": GAME_MENU,
    "test_web_game_menu.TheScrollingMutants": GAME_MENU,
    "test_web_game_menu.TheStyleMutants": GAME_MENU,
    "test_web_hub_here.TheChecksAreNotVacuous": ("tests/scripts/test_web_hub_here.py", "tests/data/hub_here*mutants.json", "asset_catalog/index.html", "tests/scripts/site_pages.py",
                                                 "tests/scripts/web_hub_here_check.js") + PAGES + ("Dockerfile", "scripts/build_site.sh"),
    "test_web_likes.TheChecksAreNotVacuous": ("tests/scripts/test_web_likes.py", "tests/data/replay_likes*mutants.json", "web/replay_likes.js", "web/history_page.js",
                                              "tests/scripts/web_likes_check.js", "tests/scripts/web_history_check.js") + WAKE_LOCK_HELPERS,
    "test_web_lobby_net.TheBudgetChecksAreNotVacuous": lobby_net("lobby_budget"),
    "test_web_lobby_net.ThePublicRoomChecksAreNotVacuous": lobby_net("public_rooms"),
    "test_web_lobby_net.TheReadyChecksAreNotVacuous": lobby_net("ready_up"),
    "test_web_lobby_net.TheReturnChecksAreNotVacuous": lobby_net("lobby_return"),
    "test_web_local_time.TheMutantsAreNoticed": ("tests/scripts/test_web_local_time.py", "tests/data/local_time*mutants.json", "web/local_time.js", "tests/scripts/web_local_time_check.js"),
    "test_web_mapmaker_ai.TheChecksAreNotVacuous": ("tests/scripts/test_web_mapmaker_ai.py", "tests/data/mapmaker_ai*mutants.json", "tests/scripts/web_mapmaker_ai_check.js",
                                                    "tests/scripts/test_web_game.py", "web/front/*.js", "web/local_time.js", "hub/aitools.py", "Original-Ants/Maps/**") + MAPMAKER_NODE,
    "test_web_mapmaker_fill.TheChecksAreNotVacuous": ("tests/scripts/test_web_mapmaker_fill.py", "tests/data/mapmaker_fill*mutants.json", "tests/scripts/web_mapmaker_fill_check.js",
                                                      "web/front/*.js", "web/local_time.js", "Original-Ants/Maps/**", "Community-Maps/**") + MAPMAKER_NODE,
    "test_web_player_name.TheChecksAreNotVacuous": ("tests/scripts/test_web_player_name.py", "tests/data/player_name*mutants.json", "tests/scripts/web_*name*", "tests/scripts/web_lobby_*",
                                                    "tests/data/*.json", "tests/data/*.txt", "include/ants_net/*.hpp", "Original-Ants/Maps/**") + PAGES + RIG,
    "test_web_plays.TheChecksAreNotVacuous": ("tests/scripts/test_web_plays.py", "tests/data/replay_plays*mutants.json", "web/replay_plays.js", "web/shell.html", "web/player_replay.js",
                                              "web/history_page.js", "include/ants_app/replay_view.hpp", "web/site/site_hooks.js", "tests/scripts/web_plays_check.js") + WAKE_LOCK_HELPERS,
    "test_web_rematch.TheChecksAreNotVacuous": ("tests/scripts/test_web_rematch.py", "tests/data/rematch*mutants.json", "tests/scripts/web_rematch*", "tests/scripts/web_lobby_*",
                                                "tests/data/*.json", "tests/data/*.txt", "include/ants_net/*.hpp") + PAGES + RIG,
    "test_web_replay_bar.TheChecksAreNotVacuous": ("tests/scripts/test_web_replay_bar.py", "tests/data/replay_bar_hide*mutants.json", "web/replay_page.js", "web/shell.html", "web/player.css",
                                                   "web/player_viewport.js", "web/player_replay.js", "docs/REPLAYS.md", "tools/check_hygiene.py", "tools/hygiene_private.py",
                                                   "tests/scripts/web_replay_bar_check.js", "tests/scripts/web_replay_check.js", "tests/scripts/quiet_time.js", "web/local_time.js") + SIZES,
    "test_web_replay_open.TheChecksAreNotVacuous": ("tests/scripts/test_web_replay_open.py", "tests/data/replay_open*mutants.json", "web/*.js", "web/*.html", "web/*.css",
                                                    "docs/REPLAYS.md", "docs/ARCHITECTURE.md", "tools/check_hygiene.py", ".gitattributes", "include/ants_replay/replay.hpp",
                                                    "src/ants_replay/player.cpp", "src/ants_sim/movement_tables_data.inc", "tests/scripts/web_replay_open_check.js",
                                                    "tests/scripts/web_map_files_check.js", "tests/scripts/replay_file_tools.js", "tests/scripts/web_seam_check.js",
                                                    "tests/scripts/site_pages.py", "tools/hygiene_private.py", "tests/data/replay_*", "Original-Ants/Maps/**", "Community-Maps/**") + SIZES,
    "test_web_seam.TheChecksAreNotVacuous": ("tests/scripts/test_web_seam.py", "tests/data/seam_stub*mutants.json", "web/site_hooks.js", "web/shell.html", "web/player_boot.js",
                                             "web/player_replay.js", "web/front/mapmaker_app.js", "tests/scripts/web_seam_check.js"),
    "test_web_shapes.TheMutantsOfThePicker": ("tests/scripts/test_web_shapes.py", "tests/data/shape_picker*mutants.json", "web/shape_picker.js", "web/shapes.js",
                                              "tests/scripts/web_shape_picker_check.js"),
    "test_web_shapes.TheMutantsOfTheTable": ("tests/scripts/test_web_shapes.py", "tests/data/shape_table*mutants.json", "web/**", "src/**/*.cpp", "include/**/*.hpp", "Dockerfile",
                                             "scripts/build_web.sh", "tests/scripts/test_web_aspect_default.py", "tests/scripts/web_aspect_key_check.js", "tests/scripts/web_game_menu_check.js",
                                             "tests/scripts/web_shape_picker_check.js") + BROWSER_RIG,
    "test_web_site_hooks.TheChecksAreNotVacuous": ("tests/scripts/test_web_site_hooks.py", "tests/data/web_site_hooks*mutants.json", "web/site/*", "web/site_hooks.js",
                                                   "tests/scripts/web_site_hooks_check.js", "tests/scripts/site_pages.py", "tests/scripts/test_web_game.py") + WAKE_LOCK_HELPERS,
    "test_web_touch_keys.TheMutants": ("tests/scripts/test_web_touch_keys.py", "tests/data/touch_keys*mutants.json", "web/touch_keys.*", "web/game_menu.js", "web/shell.html",
                                       "web/player_boot.js", "web/player_viewport.js", "web/shapes.js", "web/shape_picker.js", "web/front/name_letters.js",
                                       "tests/scripts/web_touch_keys*.js", "tests/scripts/web_edge_check.js", "tests/scripts/web_game_menu_check.js", "tests/data/game_menu_*.json") + SIZES,
    "test_web_update_notice.TheChecksAreNotVacuous": ("tests/scripts/test_web_update_notice.py", "tests/data/update_notice*mutants.json", "web/update_notice.js", "web/shell.html",
                                                     "web/player_boot.js", "tests/scripts/web_update_notice_check.js", "tools/changelog_to_html.py", "tools/public_changelog.py") + SIZES + MAPMAKER_NODE,
    "test_web_wake_lock.TheChecksAreNotVacuous": ("tests/scripts/test_web_wake_lock.py", "tests/data/wake_lock*mutants.json", "web/wake_lock.js", "web/shell.html",
                                                  "web/player_boot.js", "tests/scripts/web_wake_lock_check.js") + WAKE_LOCK_HELPERS,
}

_COMPILED = {}


def matches(pattern, path):
    rx = _COMPILED.get(pattern)
    if rx is None:
        rx = _COMPILED[pattern] = glob_to_regex(pattern)
    return bool(rx.match(path))


def is_break_check(label):
    """whether a group of run_python_tests.py (`module.Class`, with or without [K/N]) is a class that breaks the code on purpose"""
    name = label.split("[", 1)[0]
    return "." in name and bool(BREAK_NAME.search(name.split(".", 1)[1]))


def has_to_run(label, changed):
    """whether a group runs when the files `changed` changed: everything that is not in MAP does, every mapped class when MACHINERY changed, and a mapped class when a file of its entry did"""
    patterns = MAP.get(label.split("[", 1)[0])
    if patterns is None:
        return True
    return any(matches(pattern, path) for path in changed for pattern in patterns + MACHINERY)


def changed_since(base, repo=REPO):
    """(the files that differ between the merge base of `base` and HEAD, and this tree, None) or (None, why they cannot be known). An empty diff is not known either: a run that has
    nothing to compare with must not skip anything."""
    if not base:
        return None, "no base to compare with (a manual run, or a run that is not for a pull request)"

    def git(*args):
        return subprocess.run(["git", "-C", repo, *args], capture_output=True, text=True, errors="surrogateescape")

    try:
        merge = git("merge-base", base, "HEAD")
        if merge.returncode != 0 or not merge.stdout.strip():
            return None, "git finds no merge base of %s and HEAD" % base
        diff = git("diff", "--name-only", "--no-renames", "--ignore-submodules=none", "-z", merge.stdout.strip(), "--")
        untracked = git("ls-files", "--others", "--exclude-standard", "-z")
    except OSError as error:
        return None, "git did not run: %s" % error
    if diff.returncode != 0 or untracked.returncode != 0:
        return None, "git could not list what changed since %s" % base
    changed = sorted(set(p for p in (diff.stdout + untracked.stdout).split("\0") if p))
    if not changed:
        return None, "git says that nothing changed since %s" % base
    return changed, None


def choose(work, base, repo=REPO):
    """(the groups of `work` [(label, dotted name)] that run, the lines that say what was left out or why nothing was)"""
    changed, why = changed_since(base, repo)
    if changed is None:
        return work, ["break checks: all of them run: %s" % why]
    kept = [w for w in work if not is_break_check(w[0]) or has_to_run(w[0], changed)]
    left = sorted(set(w[0].split("[", 1)[0] for w in work if w not in kept))
    lines = ["break checks: %d file(s) changed since %s; %d class(es) are left out, because nothing that they check changed%s" % (len(changed), base, len(left), ":" if left else "")]
    return kept, lines + ["    " + name for name in left]
