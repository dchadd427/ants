# cgltf v1.14 (MIT License): single-header glTF 2.0 parser built as static library ants_cgltf.
# The root project declares only C++, so C is enabled here.
# Third-party warnings are isolated with -w / /W0 and SYSTEM include directories so project -DANTS_WERROR=ON
# stays clean across GCC 13-15, Apple clang, MSVC 2022/2026, and Emscripten.
enable_language(C)

add_library(ants_cgltf STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/cgltf_impl.c"
)

target_include_directories(ants_cgltf SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

if(MSVC)
    target_compile_options(ants_cgltf PRIVATE /W0)
else()
    target_compile_options(ants_cgltf PRIVATE -w)
endif()

set_target_properties(ants_cgltf PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 99
)
