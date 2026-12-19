# SDL3 + SDL3_ttf for the game program (docs/NEXTGEN_ENGINE_UPGRADE.md, Stage 1).
#
# The result is one interface target, ants_sdl3, that ants_app links: it carries SDL3's and SDL3_ttf's include directories, libraries and
# ANTS_ENABLE_SDL_TTF=1. Where the libraries come from:
#
#   Emscripten   the official Emscripten ports (--use-port=sdl3 --use-port=sdl3_ttf), compile and link flags on ants_sdl3.
#   Any native   find_package(SDL3 CONFIG) and find_package(SDL3_ttf CONFIG) first: a Homebrew prefix (brew install sdl3 sdl3_ttf), a distribution
#                package (libsdl3-dev, libsdl3-ttf-dev), or a prefix built from the release sources (CMAKE_PREFIX_PATH=...).
#   Windows      when that finds nothing, the prebuilt Visual C++ packages of the pinned releases (downloaded once by FetchContent, checked by
#                SHA-256); their CMake config files give SDL3::SDL3 and SDL3_ttf::SDL3_ttf with the DLLs, which the build copies next to ants.exe.
#   Elsewhere    ANTS_FETCH_SDL3=ON builds the pinned release sources with FetchContent (SDL3_ttf against the system FreeType, no HarfBuzz).
#
# The pinned versions: keep them in step with .github/workflows/*.yml and the Dockerfile's Emscripten release.
set(ANTS_SDL3_VERSION "3.2.30" CACHE INTERNAL "Pinned SDL3 release")
set(ANTS_SDL3_TTF_VERSION "3.2.2" CACHE INTERNAL "Pinned SDL3_ttf release")

add_library(ants_sdl3 INTERFACE)

if(EMSCRIPTEN)
    target_compile_options(ants_sdl3 INTERFACE "--use-port=sdl3" "--use-port=sdl3_ttf" "-Wno-experimental" "-Wno-dollar-in-identifier-extension")
    target_link_options(ants_sdl3 INTERFACE "--use-port=sdl3" "--use-port=sdl3_ttf" "-Wno-experimental")
    target_compile_definitions(ants_sdl3 INTERFACE ANTS_ENABLE_SDL_TTF=1)
    set(ANTS_SDL3_RUNTIME_DLLS "" CACHE INTERNAL "SDL3's and SDL3_ttf's runtime DLLs (Windows)")
    function(ants_copy_sdl3_runtime target)
    endfunction()
    return()
endif()

option(ANTS_FETCH_SDL3 "Build SDL3 and SDL3_ttf from the pinned release sources when find_package finds none (non-Windows)" OFF)

find_package(SDL3 3.2 CONFIG QUIET)
find_package(SDL3_ttf 3.2 CONFIG QUIET)

if(WIN32 AND MSVC AND (NOT SDL3_FOUND OR NOT SDL3_ttf_FOUND))
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    if(NOT SDL3_FOUND)
        FetchContent_Declare(
            SDL3_prebuilt
            URL https://github.com/libsdl-org/SDL/releases/download/release-${ANTS_SDL3_VERSION}/SDL3-devel-${ANTS_SDL3_VERSION}-VC.zip
            URL_HASH SHA256=3a93c2182ddaf64692a8907928e6a54467f0f7c1caddf3019cfa69fbf1dfe3f2
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            SOURCE_SUBDIR no-cmake-project   # (download and unpack only: the package is found through its cmake/ folder below)
        )
        FetchContent_MakeAvailable(SDL3_prebuilt)
        find_package(SDL3 ${ANTS_SDL3_VERSION} EXACT CONFIG REQUIRED PATHS "${sdl3_prebuilt_SOURCE_DIR}/cmake" NO_DEFAULT_PATH)
    endif()
    if(NOT SDL3_ttf_FOUND)
        FetchContent_Declare(
            SDL3_ttf_prebuilt
            URL https://github.com/libsdl-org/SDL_ttf/releases/download/release-${ANTS_SDL3_TTF_VERSION}/SDL3_ttf-devel-${ANTS_SDL3_TTF_VERSION}-VC.zip
            URL_HASH SHA256=67805c5babfc49ca0c56882dc9b8cabbcdd1e6f9edde10ddac91ddb38f3afb8c
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            SOURCE_SUBDIR no-cmake-project   # (download and unpack only: the package is found through its cmake/ folder below)
        )
        FetchContent_MakeAvailable(SDL3_ttf_prebuilt)
        find_package(SDL3_ttf ${ANTS_SDL3_TTF_VERSION} EXACT CONFIG REQUIRED PATHS "${sdl3_ttf_prebuilt_SOURCE_DIR}/cmake" NO_DEFAULT_PATH)
    endif()
elseif(ANTS_FETCH_SDL3 AND (NOT SDL3_FOUND OR NOT SDL3_ttf_FOUND))
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    if(NOT SDL3_FOUND)
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            SDL3_src
            URL https://github.com/libsdl-org/SDL/releases/download/release-${ANTS_SDL3_VERSION}/SDL3-${ANTS_SDL3_VERSION}.tar.gz
            URL_HASH SHA256=4c3b09330d866dc52eb65b66259a6684ad387252ca8c57901b3a2b534eb42e3d
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(SDL3_src)
    endif()
    if(NOT SDL3_ttf_FOUND)
        set(SDLTTF_VENDORED OFF CACHE BOOL "" FORCE)
        set(SDLTTF_HARFBUZZ OFF CACHE BOOL "" FORCE)
        set(SDLTTF_PLUTOSVG OFF CACHE BOOL "" FORCE)
        set(SDLTTF_SAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            SDL3_ttf_src
            URL https://github.com/libsdl-org/SDL_ttf/releases/download/release-${ANTS_SDL3_TTF_VERSION}/SDL3_ttf-${ANTS_SDL3_TTF_VERSION}.tar.gz
            URL_HASH SHA256=63547d58d0185c833213885b635a2c0548201cc8f301e6587c0be1a67e1e045d
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(SDL3_ttf_src)
    endif()
endif()

if(NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "SDL3 ${ANTS_SDL3_VERSION} (3.2 or newer) was not found. Install it (brew install sdl3 sdl3_ttf / libsdl3-dev libsdl3-ttf-dev), point CMAKE_PREFIX_PATH at a prefix that has it, or configure with -DANTS_FETCH_SDL3=ON. A build of the libraries and tools alone needs no SDL: -DANTS_BUILD_APP=OFF.")
endif()
target_link_libraries(ants_sdl3 INTERFACE SDL3::SDL3)
if(TARGET SDL3_ttf::SDL3_ttf)
    target_link_libraries(ants_sdl3 INTERFACE SDL3_ttf::SDL3_ttf)
    target_compile_definitions(ants_sdl3 INTERFACE ANTS_ENABLE_SDL_TTF=1)
else()
    message(WARNING "SDL3_ttf was not found: the game builds with its bitmap font only (no TrueType text).")
endif()

# The runtime DLLs that a Windows build copies next to each program that links ants_app: ANTS_SDL3_RUNTIME_DLLS, and ants_copy_sdl3_runtime(<target>).
# (Found here, as files: find_package's imported targets are seen in this folder only, not in tests/, which copies them too. A library built from the sources
# by FetchContent is a target of the whole build: its file is a generator expression.)
set(ants_sdl3_dlls "")
if(WIN32)
    foreach(lib IN ITEMS SDL3::SDL3 SDL3_ttf::SDL3_ttf)
        if(NOT TARGET ${lib})
            continue()
        endif()
        get_target_property(real ${lib} ALIASED_TARGET)
        if(NOT real)
            set(real ${lib})
        endif()
        get_target_property(lib_type ${real} TYPE)
        if(NOT lib_type STREQUAL "SHARED_LIBRARY")
            continue()
        endif()
        get_target_property(imported ${real} IMPORTED)
        if(NOT imported)
            list(APPEND ants_sdl3_dlls "$<TARGET_FILE:${real}>")
            continue()
        endif()
        get_target_property(dll ${real} IMPORTED_LOCATION)
        if(NOT dll)
            get_target_property(configs ${real} IMPORTED_CONFIGURATIONS)
            foreach(config IN LISTS configs)
                get_target_property(dll ${real} IMPORTED_LOCATION_${config})
                if(dll)
                    break()
                endif()
            endforeach()
        endif()
        if(dll)
            list(APPEND ants_sdl3_dlls "${dll}")
        else()
            message(WARNING "${lib}: no DLL found to copy next to the programs")
        endif()
    endforeach()
endif()
set(ANTS_SDL3_RUNTIME_DLLS "${ants_sdl3_dlls}" CACHE INTERNAL "SDL3's and SDL3_ttf's runtime DLLs (Windows)")

function(ants_copy_sdl3_runtime target)
    if(NOT WIN32 OR NOT ANTS_SDL3_RUNTIME_DLLS)
        return()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ANTS_SDL3_RUNTIME_DLLS} "$<TARGET_FILE_DIR:${target}>")
endfunction()
