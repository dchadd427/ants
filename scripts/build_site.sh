#!/usr/bin/env bash
# The site's web build: the public build (build_web.sh: the game page, the Map Maker, the catalog and the map core) and then the files of the site added to dist/ with the same stamps: the front page, the
# match history and Legal pages, the bar at the top and the counter, the pages' scripts of the history, plays, hearts and the hub, the Home screens, the map pages and the robots and sitemap files, the
# admin page and the skills for a person's AI, and the site's half of the seam (web/site/, which takes the place of the stub). It is the only file that copies a file of the site (build_web.sh names none).
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build_web"
DIST_DIR="${SCRIPT_DIR}/dist"

bash "${SCRIPT_DIR}/scripts/build_web.sh"
. "${BUILD_DIR}/stamps.sh"      # GAME_VERSION, BUILD_ID, BUILD_DATE and SITE_ORIGIN of that build

echo "==> Adding the site to ${DIST_DIR}..."
# The map pages (docs/MAP_PAGES.md: one for each map of the library, and the index), made from the library with the same stamps and address; their sitemap (sitemap-library.xml, named by robots.txt) lists them (the image's nginx, docker/nginx.conf, serves /map/NAME and /map-library from them)
MAP_SITE="${BUILD_DIR}/map_site"
python3 "${SCRIPT_DIR}/tools/map_pages.py" "${SITE_ORIGIN}" "${MAP_SITE}" --version "${GAME_VERSION}" --build-id "${BUILD_ID}" --build-date "${BUILD_DATE}"
cp -R "${MAP_SITE}/html/." "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/map_pages.css" "${SCRIPT_DIR}/web/map_library.js" "${SCRIPT_DIR}/web/map_plays.js" "${DIST_DIR}/"
# robots.txt and sitemap.xml, made with the address that the pages name themselves by (docs/BUILD_AND_RUN_DOCKER.md "Search engines and share cards")
python3 "${SCRIPT_DIR}/tools/seo_files.py" "${SITE_ORIGIN}" "${DIST_DIR}" --pages "${MAP_SITE}/addresses.txt"
LOBBY_BUILD_NUMBER="$(printf '%s' "${ANTS_BUILD_NUMBER:-}" | tr -cd '0-9')"
LOBBY_STAMP="data-version=\"${GAME_VERSION}\" data-build=\"${BUILD_ID}\" data-built=\"${BUILD_DATE}\""
if [ -n "${LOBBY_BUILD_NUMBER}" ]; then LOBBY_STAMP="${LOBBY_STAMP} data-build-number=\"${LOBBY_BUILD_NUMBER}\""; fi
sed -e "s|<header class=\"topnav\">|<header class=\"topnav\" ${LOBBY_STAMP}>|" -e "s|@@SITE_ORIGIN@@|${SITE_ORIGIN}|g" "${SCRIPT_DIR}/electron-client/renderer/index.html" > "${DIST_DIR}/lobby.html"
cp -f "${SCRIPT_DIR}/electron-client/renderer/styles.css" "${SCRIPT_DIR}/electron-client/renderer/compact_rooms.css" "${SCRIPT_DIR}/electron-client/renderer/themes.css" "${SCRIPT_DIR}/electron-client/renderer/map_picker.css" "${SCRIPT_DIR}/electron-client/renderer/match_detail.css" "${SCRIPT_DIR}/electron-client/renderer/chat_plus.css" "${SCRIPT_DIR}/electron-client/renderer/chat_images.css" "${SCRIPT_DIR}/electron-client/renderer/chat_talk.css" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/electron-client/renderer/app.js" "${SCRIPT_DIR}/electron-client/renderer/desktop_handoff.js" "${SCRIPT_DIR}/electron-client/renderer/client_updater.js" "${SCRIPT_DIR}/electron-client/renderer/mobile_navigation.js" "${SCRIPT_DIR}/electron-client/renderer/profile_images.js" "${SCRIPT_DIR}/electron-client/renderer/platform_bridge.js" "${SCRIPT_DIR}/electron-client/renderer/auth_popup_done.js" "${SCRIPT_DIR}/electron-client/renderer/name_sheet.js" "${SCRIPT_DIR}/electron-client/renderer/match_detail.js" "${SCRIPT_DIR}/electron-client/renderer/match_history.js" "${SCRIPT_DIR}/electron-client/renderer/map_picker.js" "${SCRIPT_DIR}/electron-client/renderer/chat_plus.js" "${SCRIPT_DIR}/electron-client/renderer/chat_images.js" "${SCRIPT_DIR}/electron-client/renderer/chat_talk.js" "${SCRIPT_DIR}/electron-client/renderer/hotkeys_ui.js" "${SCRIPT_DIR}/electron-client/renderer/gamepad_ui.js" "${SCRIPT_DIR}/electron-client/renderer/ui_modals.js" "${DIST_DIR}/"
mkdir -p "${DIST_DIR}/src" "${DIST_DIR}/assets/ui_3d/lobby_art" "${DIST_DIR}/assets/ui_3d/map_previews_3d"
cp -f "${SCRIPT_DIR}/electron-client/src/themes.js" "${SCRIPT_DIR}/electron-client/src/settings_ini.js" "${SCRIPT_DIR}/electron-client/src/lobby_pool.js" "${SCRIPT_DIR}/electron-client/src/lobby_teams.js" "${SCRIPT_DIR}/electron-client/src/map_catalog.js" "${SCRIPT_DIR}/electron-client/src/build_info.js" "${SCRIPT_DIR}/electron-client/src/protocol_guard.js" "${SCRIPT_DIR}/electron-client/src/web_tab_guard.js" "${DIST_DIR}/src/"
cp -f "${SCRIPT_DIR}/assets/ui_3d/app_icon_3d.png" "${SCRIPT_DIR}/assets/ui_3d/ants_logo.png" "${DIST_DIR}/assets/ui_3d/"
cp -f "${SCRIPT_DIR}/assets/ui_3d/lobby_art"/* "${DIST_DIR}/assets/ui_3d/lobby_art/"
cp -f "${SCRIPT_DIR}/assets/ui_3d/map_previews_3d"/* "${DIST_DIR}/assets/ui_3d/map_previews_3d/"
for PAGE in matches match legal; do                              # the pages of the match history (the list, one match) and the Legal page
    sed -e "s/@@GAME_VERSION@@/${GAME_VERSION}/g" -e "s/@@BUILD_ID@@/${BUILD_ID}/g" -e "s/@@BUILD_DATE@@/${BUILD_DATE}/g" -e "s/@@SITE_TITLE@@//g" -e "s/@@SITE_FOOTER@@//g" -e "s|@@SITE_ORIGIN@@|${SITE_ORIGIN}|g" "${SCRIPT_DIR}/web/${PAGE}.html" > "${DIST_DIR}/${PAGE}.html"
done
cp -f "${SCRIPT_DIR}/web/matches.css" "${DIST_DIR}/"                                                                                                                                                # ... their stylesheet
cp -f "${SCRIPT_DIR}/web/site_nav.css" "${DIST_DIR}/"                                                                                                                                              # the bar at the top of every page (its style and its Menu)
cp -f "${SCRIPT_DIR}/web/site_nav.js" "${DIST_DIR}/"
if [ -d "${SCRIPT_DIR}/web/site" ]; then cp -f "${SCRIPT_DIR}/web/site"/* "${DIST_DIR}/"; fi                                                                                                        # ... and the site's half, which takes its place when the tree has one
cp -f "${SCRIPT_DIR}/web/analytics.js" "${DIST_DIR}/"                                                                                                                                    # the counter of the site's visits (docs/ANALYTICS.md)
cp -f "${SCRIPT_DIR}/web/history_page.js" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/match_stats.js" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/match_stats.css" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/death_map.js" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/death_map.css" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/replay_activity.js" "${SCRIPT_DIR}/web/replay_activity.css" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/replay_plays.js" "${SCRIPT_DIR}/web/replay_likes.js" "${DIST_DIR}/"                                                                    # the play counter of the replay page and the plays and hearts of the match pages
cp -f "${SCRIPT_DIR}/web/replay_stats.css" "${DIST_DIR}/"
cp -f "${SCRIPT_DIR}/web/hub_here.js" "${DIST_DIR}/"
sed -e "s/@@GAME_VERSION@@/${GAME_VERSION}/g" -e "s/@@BUILD_ID@@/${BUILD_ID}/g" -e "s/@@BUILD_DATE@@/${BUILD_DATE}/g" "${SCRIPT_DIR}/web/admin.html" > "${DIST_DIR}/admin.html"   # the admin page (docs/MAP_SUBMISSIONS.md): typed by hand, with the bar and its stamps
cp -f "${SCRIPT_DIR}/web/admin.css" "${SCRIPT_DIR}/web/admin_map_pick.js" "${SCRIPT_DIR}/web/admin_bots.js" "${SCRIPT_DIR}/web/admin_rooms.js" "${SCRIPT_DIR}/web/admin_analytics.js" "${SCRIPT_DIR}/web/admin_analytics.css" "${SCRIPT_DIR}/web/admin_discord.js" "${SCRIPT_DIR}/web/admin_page.js" "${DIST_DIR}/"
printf '{"front": "lobby.html"}\n' > "${DIST_DIR}/serve_web.json"      # tools/serve_web.py: the front page of this folder is the lobby
python3 "${SCRIPT_DIR}/tools/make_ai_skills.py" --build "${DIST_DIR}"        # the skills for a person's AI (docs/MAP_AI.md, "The skills"), served at /ai/skills/

echo "========================================================"
echo " The site is in: ${DIST_DIR}"
echo " To test locally in your browser:"
echo "   python3 tools/serve_web.py --dist dist"
echo " Then navigate to: http://localhost:8080/ (the front page; the game page is /play) (the clean page addresses /matches, /match, /legal and /mapmaker are served as the image's nginx does)"
echo " (tools/web_without_docker.py builds and serves the site with nginx: docs/BUILD_AND_RUN_DOCKER.md)"
echo "========================================================"
