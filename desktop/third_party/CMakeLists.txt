# Pinned submodules, see .gitmodules. EXCLUDE_FROM_ALL builds only what we link, and SYSTEM
# keeps their headers out of our warnings.
foreach(_lib fmt/CMakeLists.txt json/CMakeLists.txt doctest/CMakeLists.txt imgui/imgui.h miniz/miniz.h
             stb/stb_image.h)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_lib}")
        message(FATAL_ERROR
            "desktop/third_party/${_lib} is missing. Run: git submodule update --init --depth 1")
    endif()
endforeach()

set(FMT_INSTALL OFF)
add_subdirectory(fmt EXCLUDE_FROM_ALL SYSTEM)

set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
add_subdirectory(json EXCLUDE_FROM_ALL SYSTEM)

if(B2OP_BUILD_TESTS)
    set(DOCTEST_WITH_TESTS OFF CACHE INTERNAL "")
    set(DOCTEST_NO_INSTALL ON CACHE INTERNAL "")
    add_subdirectory(doctest EXCLUDE_FROM_ALL SYSTEM)
endif()

# b2op::sdl is SDL3, from the system or linked statically from the submodule.
add_library(b2op_sdl INTERFACE)
add_library(b2op::sdl ALIAS b2op_sdl)
if(B2OP_SYSTEM_DEPS)
    # 3.2 is what Debian 13 ships: use nothing newer without a fallback.
    find_package(SDL3 3.2 REQUIRED CONFIG GLOBAL)
    target_link_libraries(b2op_sdl INTERFACE SDL3::SDL3)
else()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/SDL/CMakeLists.txt")
        message(FATAL_ERROR "desktop/third_party/SDL is empty. Run: git submodule update --init --depth 1")
    endif()
    set(SDL_SHARED OFF CACHE INTERNAL "")
    set(SDL_STATIC ON CACHE INTERNAL "")
    set(SDL_TEST_LIBRARY OFF CACHE INTERNAL "")
    set(SDL_TESTS OFF CACHE INTERNAL "")
    set(SDL_EXAMPLES OFF CACHE INTERNAL "")
    set(SDL_INSTALL OFF CACHE INTERNAL "")
    add_subdirectory(SDL EXCLUDE_FROM_ALL SYSTEM)
    target_link_libraries(b2op_sdl INTERFACE SDL3::SDL3-static)
endif()

# libcurl is for Linux only; Windows brings its own HTTP client.
if(NOT WIN32)
    find_package(CURL REQUIRED GLOBAL)
endif()

# Dear ImGui, docking branch, with the SDL3 backends. It has no build files of its own.
add_library(b2op_imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_demo.cpp # empty without the demo windows, but ImGui wants it linked
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_sdl3.cpp
    imgui/backends/imgui_impl_sdlrenderer3.cpp)
add_library(b2op::imgui ALIAS b2op_imgui)
target_include_directories(b2op_imgui SYSTEM PUBLIC imgui imgui/misc/cpp)
target_sources(b2op_imgui PRIVATE imgui/misc/cpp/imgui_stdlib.cpp)
target_compile_definitions(b2op_imgui PUBLIC
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS
    IMGUI_DISABLE_DEMO_WINDOWS
    IMGUI_DISABLE_DEFAULT_FONT # we bring our own
    $<$<CONFIG:Release>:IMGUI_DISABLE_DEBUG_TOOLS>)
target_link_libraries(b2op_imgui PUBLIC b2op_sdl)

# miniz for zip files. Its own build files generate one header and install things; the four
# sources are all we need.
add_library(b2op_miniz STATIC miniz/miniz.c miniz/miniz_tdef.c miniz/miniz_tinfl.c miniz/miniz_zip.c)
add_library(b2op::miniz ALIAS b2op_miniz)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/miniz/miniz_export.h" "#pragma once\n#define MINIZ_EXPORT\n")
target_include_directories(b2op_miniz SYSTEM PUBLIC miniz "${CMAKE_CURRENT_BINARY_DIR}/miniz")
# Only what zip files need: no time functions, no zlib names that could clash.
target_compile_definitions(b2op_miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES MINIZ_NO_TIME)

# stb_image: PNG, JPEG, GIF and BMP for the image viewer. Its implementation is compiled here,
# away from our warnings.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stb/stb_image.c"
    "#define STB_IMAGE_IMPLEMENTATION\n#define STBI_ONLY_PNG\n#define STBI_ONLY_JPEG\n#define STBI_ONLY_GIF\n"
    "#define STBI_ONLY_BMP\n#include <stb_image.h>\n")
add_library(b2op_stb_image STATIC "${CMAKE_CURRENT_BINARY_DIR}/stb/stb_image.c")
add_library(b2op::stb_image ALIAS b2op_stb_image)
target_include_directories(b2op_stb_image SYSTEM PUBLIC stb)
target_compile_definitions(b2op_stb_image PUBLIC STBI_NO_STDIO)
