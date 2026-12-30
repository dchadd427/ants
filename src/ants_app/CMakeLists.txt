if(EMSCRIPTEN)
    set(SDL2_INCLUDE_DIRS "")
    set(SDL2_LIBRARIES "")
else()
    # SDL2 configuration
    find_package(SDL2 QUIET)
    if(NOT SDL2_FOUND AND NOT DEFINED SDL2_INCLUDE_DIRS)
        find_path(SDL2_INCLUDE_DIRS SDL.h PATH_SUFFIXES SDL2 /opt/homebrew/include/SDL2 /opt/homebrew/opt/sdl2/include/SDL2)
        find_library(SDL2_LIBRARIES NAMES SDL2 PATHS /opt/homebrew/lib /opt/homebrew/opt/sdl2/lib)
    endif()

    if(NOT SDL2_INCLUDE_DIRS)
        set(SDL2_INCLUDE_DIRS "/opt/homebrew/opt/sdl2/include/SDL2")
        set(SDL2_LIBRARIES "-L/opt/homebrew/opt/sdl2/lib -lSDL2")
    endif()

    # SDL2_ttf configuration
    if(NOT DEFINED SDL2_TTF_INCLUDE_DIRS)
        find_package(SDL2_ttf QUIET)
        if(NOT SDL2_TTF_FOUND)
            find_path(SDL2_TTF_INCLUDE_DIRS SDL_ttf.h PATH_SUFFIXES SDL2 /opt/homebrew/include/SDL2 /opt/homebrew/opt/sdl2_ttf/include/SDL2)
            find_library(SDL2_TTF_LIBRARIES NAMES SDL2_ttf PATHS /opt/homebrew/lib /opt/homebrew/opt/sdl2_ttf/lib)
        endif()

        if(NOT SDL2_TTF_INCLUDE_DIRS AND EXISTS "/opt/homebrew/opt/sdl2_ttf/include/SDL2/SDL_ttf.h")
            set(SDL2_TTF_INCLUDE_DIRS "/opt/homebrew/opt/sdl2_ttf/include/SDL2")
            set(SDL2_TTF_LIBRARIES "-L/opt/homebrew/opt/sdl2_ttf/lib -lSDL2_ttf")
        endif()
    endif()
endif()

add_library(ants_app STATIC
    audio_mixer.cpp
    audio_mixer_synth.cpp
    config_store.cpp
    data_root.cpp
    rejoin_store.cpp
    midi_player.cpp
    gl_api.cpp
    render_backend_sdl.cpp
    render_backend_gl2d.cpp
    scene_list.cpp
    render3d/camera_3d.cpp
    render3d/gl_shader.cpp
    render3d/model_pack.cpp
    render3d/gltf_asset.cpp
    render3d/gltf_gpu.cpp
    render3d/terrain_3d.cpp
    render3d/death_skull_3d.cpp
    render3d/units_3d.cpp
    render3d/items_3d.cpp
    render3d/vfx_3d_collect.cpp
    render3d/vfx_3d_weather.cpp
    render3d/vfx_3d.cpp
    render3d/tutorial_beacons_3d.cpp
    render3d/renderer_3d.cpp
    render3d/renderer_3d_showcase.cpp
    render3d/start_backdrop_mood.cpp
    renderer.cpp
    renderer_textures.cpp
    renderer_health.cpp
    renderer_art.cpp
    app_icon.cpp
    png_decode.cpp
    renderer_numbers.cpp
    renderer_text.cpp
    renderer_dialog_text.cpp
    renderer_terrain.cpp
    renderer_units.cpp
    renderer_world_image.cpp
    hud.cpp
    hud_3d.cpp
    hud_3d_render.cpp
    hud_replay_3d.cpp
    hud_replay_3d_render.cpp
    hud_input.cpp
    hud_radar.cpp
    hud_match_start.cpp
    hud_alliance.cpp
    hud_windows.cpp
    hud_chat.cpp
    hud_keys.cpp
    hud_pointer.cpp
    group_special_queue.cpp
    minimap_tables.cpp
    map_preview.cpp
    map_thumbnail.cpp
    png_encode.cpp
    screenshot.cpp
    wide_page.cpp
    setup_layout.cpp
    page_layout.cpp
    results_layout.cpp
    pedestal.cpp
    ui_anim.cpp
    scorecard.cpp
    scorecard_3d.cpp
    scorecard_3d_render.cpp
    potg_overlay_3d.cpp
    match_report.cpp
    live_match_stats.cpp
    map_select.cpp
    map_select_wide.cpp
    map_select_3d.cpp
    map_select_3d_colors.cpp
    map_select_3d_preview.cpp
    map_select_3d_render.cpp
    launch_sync_3d.cpp
    options_state.cpp
    hotkeys.cpp
    game_menu_panel.cpp
    game_menu_panel_controls.cpp
    text_layout.cpp
    latency_corner.cpp
    connections_overlay.cpp
    net_overlay.cpp
    start_menu.cpp
    start_menu_view.cpp
    start_menu_3d.cpp
    start_menu_3d_render.cpp
    chat_rate_limiter.cpp
    hub_chat_panel_3d.cpp
    online_lobbies_3d.cpp
    menu_backdrop_3d.cpp
    touch_control.cpp
    touch_feedback.cpp
    gamepad.cpp
    room_chat.cpp
    host_lookup.cpp
    http_client.cpp
    rejoin_check.cpp
    lobby_directory.cpp
    hub_client.cpp
    hub_protocol.cpp
    hub_token_store.cpp
    application.cpp
    application_args.cpp
    application_colors.cpp
    application_match.cpp
    application_input.cpp
    application_sim.cpp
    application_render.cpp
    application_menu.cpp
    application_game_menu.cpp
    game_menu.cpp
    application_replay.cpp
    auto_camera.cpp
    others_view.cpp
    application_maps.cpp
    map_catalog_client.cpp
    map_fetch.cpp
    application_touch.cpp
    application_gamepad.cpp
    application_view.cpp
    application_net.cpp
    tutorial_mode.cpp
    tutorial_mode_advanced.cpp
    tutorial_mode_snapshot.cpp
    tutorial_overlay_3d.cpp
    application_tutorial.cpp
)

if(NOT EMSCRIPTEN)
    target_sources(ants_app PRIVATE lan_list.cpp)       # UDP sockets exist on native platforms only
    find_package(Threads REQUIRED)                      # the start menu looks a server's name up on a worker thread (host_lookup.cpp)
    target_link_libraries(ants_app PUBLIC Threads::Threads)
endif()

target_include_directories(ants_app PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>
    $<INSTALL_INTERFACE:include>
)
if(SDL2_INCLUDE_DIRS)
    target_include_directories(ants_app PUBLIC ${SDL2_INCLUDE_DIRS})
endif()
if(SDL2_TTF_INCLUDE_DIRS)
    target_include_directories(ants_app PUBLIC ${SDL2_TTF_INCLUDE_DIRS})
endif()

target_link_libraries(ants_app PUBLIC
    ants_ai
    ants_replay
    ants_net
    ants_sim
    ants_assets
    ants_version     # the generated ants_app/version.hpp (from the file VERSION) and ants::BUILD_ID: the root CMakeLists.txt
)
if(TARGET ants_cgltf)
    target_link_libraries(ants_app PUBLIC ants_cgltf)
endif()
if(SDL2_LIBRARIES)
    target_link_libraries(ants_app PUBLIC ${SDL2_LIBRARIES})
endif()
if(SDL2_TTF_LIBRARIES)
    target_compile_definitions(ants_app PUBLIC ANTS_ENABLE_SDL_TTF=1)
    target_link_libraries(ants_app PUBLIC ${SDL2_TTF_LIBRARIES})
endif()

if(APPLE AND NOT EMSCRIPTEN)
    target_link_libraries(ants_app PUBLIC
        "-framework AudioToolbox"
        "-framework CoreFoundation"
        "-framework CoreAudio"
        "-framework Security"     # macOS Keychain for OS-protected Discord Hub session token storage
        objc                      # the Objective-C runtime: the application asks the window whether it is in a fullscreen Space (os_fullscreen)
    )
endif()

if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_link_libraries(ants_app PUBLIC ${CMAKE_DL_LIBS})  # runtime dlopen of libsecret-1.so.0 for Linux keyring storage
endif()

if(WIN32)
    target_link_libraries(ants_app PUBLIC ws2_32 winmm crypt32)
endif()

set_target_properties(ants_app PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    OUTPUT_NAME "ants_app"
)

add_executable(ants
    main.cpp
)

# The program file's icon and Win32 version metadata on Windows: the sculpted 3D app icon (assets/ui_3d/ants_3d.ico) and VS_VERSION_INFO, set by ants_3d.rc
if(MSVC)
    enable_language(RC)
    target_sources(ants PRIVATE ants_3d.rc)
    set_target_properties(ants PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_options(ants PRIVATE "/ENTRY:mainCRTStartup")
endif()

target_link_libraries(ants PRIVATE
    ants_app
)

if(WIN32 AND DEFINED SDL2_DLL)
    add_custom_command(TARGET ants POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SDL2_DLL}" "$<TARGET_FILE_DIR:ants>"
    )
endif()
if(WIN32 AND DEFINED SDL2_TTF_DLL)
    add_custom_command(TARGET ants POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SDL2_TTF_DLL}" "$<TARGET_FILE_DIR:ants>"
    )
endif()

if(EMSCRIPTEN)
    set(ANTS_WEBGL_FLAGS "-sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2" CACHE STRING "WebGL Emscripten link flags")
    target_compile_definitions(ants_app PUBLIC ANTS_ENABLE_SDL_TTF=1)
    target_compile_options(ants_app PUBLIC "-sUSE_SDL=2" "-sUSE_SDL_TTF=2" "-msimd128")
    target_compile_options(ants PRIVATE "-sUSE_SDL=2" "-sUSE_SDL_TTF=2" "-msimd128")
    set_target_properties(ants PROPERTIES
        OUTPUT_NAME "index"
        SUFFIX ".html"
        LINK_FLAGS "-sUSE_SDL=2 -sUSE_SDL_TTF=2 -msimd128 ${ANTS_WEBGL_FLAGS} -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=268435456 -sMAXIMUM_MEMORY=536870912 -sWASM=1 -sFORCE_FILESYSTEM=1 -sEXPORTED_RUNTIME_METHODS=['FS','UTF8ToString','stringToUTF8','lengthBytesUTF8','stackSave','stackRestore','stackAlloc','ccall'] --preload-file ${CMAKE_SOURCE_DIR}/assets/maps@assets/maps --preload-file ${CMAKE_SOURCE_DIR}/assets/tutorial@assets/tutorial --preload-file ${CMAKE_SOURCE_DIR}/assets/audio@assets/audio --preload-file ${CMAKE_SOURCE_DIR}/assets/fonts@assets/fonts --preload-file ${CMAKE_SOURCE_DIR}/assets/metadata/anim_meta.bin@assets/metadata/anim_meta.bin --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/cursors@assets/ui_3d/cursors --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/ants_logo.png@assets/ui_3d/ants_logo.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/app_icon_3d.png@assets/ui_3d/app_icon_3d.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/btn_icons.png@assets/ui_3d/btn_icons.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/btn_primary_idle.png@assets/ui_3d/btn_primary_idle.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/btn_primary_hover.png@assets/ui_3d/btn_primary_hover.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/btn_secondary_idle.png@assets/ui_3d/btn_secondary_idle.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/btn_secondary_hover.png@assets/ui_3d/btn_secondary_hover.png --preload-file ${CMAKE_SOURCE_DIR}/assets/ui_3d/btn_rejoin_idle.png@assets/ui_3d/btn_rejoin_idle.png --preload-file ${CMAKE_SOURCE_DIR}/assets/models_3d/manifest_3d.json@assets/models_3d/manifest_3d.json --preload-file ${CMAKE_SOURCE_DIR}/assets/models_3d/textures_3d.pack@assets/models_3d/textures_3d.pack --preload-file ${CMAKE_SOURCE_DIR}/assets/models_3d/ants_3d.pack@assets/models_3d/ants_3d.pack --preload-file ${CMAKE_SOURCE_DIR}/assets/models_3d/items_3d.pack@assets/models_3d/items_3d.pack --preload-file ${CMAKE_SOURCE_DIR}/assets/models_3d/terrain_3d.pack@assets/models_3d/terrain_3d.pack --shell-file ${CMAKE_SOURCE_DIR}/web/shell.html"
    )
endif()

if(EMSCRIPTEN)
    # Keep Fullscreen strictly page-owned on #game-stage (web/player_viewport.js) so SDL's
    # Emscripten backend never calls document.exitFullscreen() on SDL_EVENT_WINDOW_SHOWN
    # or hijacks #canvas fullscreen on visibilitychange (#737).
    target_link_options(ants PRIVATE "--js-library=${CMAKE_CURRENT_SOURCE_DIR}/emscripten_fullscreen_noop.js")
    set_property(TARGET ants APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/emscripten_fullscreen_noop.js")
endif()
