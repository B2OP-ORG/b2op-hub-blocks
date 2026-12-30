# Pinned submodules, see .gitmodules. EXCLUDE_FROM_ALL builds only what we link, and SYSTEM
# keeps their headers out of our warnings.
foreach(_lib fmt/CMakeLists.txt json/CMakeLists.txt doctest/CMakeLists.txt imgui/imgui.h miniz/miniz.h
             stb/stb_image.h lvgl/lvgl.h md4c/src/md4c.h)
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

# b2op::freetype rasterises the fonts, with hinting: small text stays sharp. From the system or
# linked statically from the submodule, without the libraries it can use for other font formats.
add_library(b2op_freetype INTERFACE)
add_library(b2op::freetype ALIAS b2op_freetype)
if(B2OP_SYSTEM_DEPS)
    # 2.13 is what Debian 13 ships.
    find_package(Freetype 2.13 REQUIRED GLOBAL)
    target_link_libraries(b2op_freetype INTERFACE Freetype::Freetype)
else()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/freetype/CMakeLists.txt")
        message(FATAL_ERROR "desktop/third_party/freetype is empty. Run: git submodule update --init --depth 1")
    endif()
    foreach(_ft_dep ZLIB BZIP2 PNG HARFBUZZ BROTLI)
        set(FT_DISABLE_${_ft_dep} ON CACHE INTERNAL "")
    endforeach()
    set(SKIP_INSTALL_ALL ON CACHE INTERNAL "")
    add_subdirectory(freetype EXCLUDE_FROM_ALL SYSTEM)
    target_link_libraries(b2op_freetype INTERFACE freetype)
endif()

# libcurl is for Linux only; Windows brings its own HTTP client.
if(NOT WIN32)
    find_package(CURL REQUIRED GLOBAL)
endif()

# Dear ImGui, docking branch, with the SDL3 backends. It has no build files of its own.
#
# The core files are compiled from copies, with one change of ours, so that the submodule stays
# as released and every file sees the same imgui_internal.h. The change: a dock node flag,
# ImGuiDockNodeFlags_TabBarScrollNoButtons_, that keeps the tabs at their full width and lets
# them scroll without ImGui's arrow buttons; the editor area draws a scrollbar instead.
set(B2OP_IMGUI_DIR "${CMAKE_CURRENT_BINARY_DIR}/imgui")
function(b2op_copy_imgui file)
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/imgui/${file}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" text)
    if(ARGC EQUAL 3)
        string(FIND "${text}" "${ARGV1}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "The ImGui change no longer fits imgui/${file}; redo it for this version of ImGui.")
        endif()
        string(REPLACE "${ARGV1}" "${ARGV2}" text "${text}")
    endif()
    file(WRITE "${B2OP_IMGUI_DIR}/${file}.new" "${text}")
    file(COPY_FILE "${B2OP_IMGUI_DIR}/${file}.new" "${B2OP_IMGUI_DIR}/${file}" ONLY_IF_DIFFERENT)
    file(REMOVE "${B2OP_IMGUI_DIR}/${file}.new")
endfunction()
b2op_copy_imgui(imgui_internal.h
    [=[    ImGuiDockNodeFlags_DockedWindowsInFocusRoute= 1 << 18,]=]
    [=[    ImGuiDockNodeFlags_TabBarScrollNoButtons_   = 1 << 23,  //       // b2op: tabs keep their width and scroll, without arrow buttons or mouse wheel.
    ImGuiDockNodeFlags_DockedWindowsInFocusRoute= 1 << 18,]=])
b2op_copy_imgui(imgui.cpp
    [=[    tab_bar_flags |= ImGuiTabBarFlags_DrawSelectedOverline;
]=]
    [=[    tab_bar_flags |= ImGuiTabBarFlags_DrawSelectedOverline;
    if (node->MergedFlags & ImGuiDockNodeFlags_TabBarScrollNoButtons_) // b2op
        tab_bar_flags = (tab_bar_flags & ~ImGuiTabBarFlags_FittingPolicyMask_) | ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_NoTabListScrollingButtons;
]=])
foreach(_file imgui_demo.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp)
    b2op_copy_imgui(${_file})
endforeach()

add_library(b2op_imgui STATIC
    ${B2OP_IMGUI_DIR}/imgui.cpp
    ${B2OP_IMGUI_DIR}/imgui_demo.cpp # empty without the demo windows, but ImGui wants it linked
    ${B2OP_IMGUI_DIR}/imgui_draw.cpp
    ${B2OP_IMGUI_DIR}/imgui_tables.cpp
    ${B2OP_IMGUI_DIR}/imgui_widgets.cpp
    imgui/backends/imgui_impl_sdl3.cpp
    imgui/backends/imgui_impl_sdlrenderer3.cpp
    imgui/misc/freetype/imgui_freetype.cpp)
add_library(b2op::imgui ALIAS b2op_imgui)
# The copies first: their imgui_internal.h is the one with the change.
target_include_directories(b2op_imgui SYSTEM PUBLIC ${B2OP_IMGUI_DIR} imgui imgui/misc/cpp imgui/misc/freetype)
target_sources(b2op_imgui PRIVATE imgui/misc/cpp/imgui_stdlib.cpp)
target_compile_definitions(b2op_imgui PUBLIC
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS
    IMGUI_DISABLE_DEMO_WINDOWS
    IMGUI_DISABLE_DEFAULT_FONT # we bring our own
    IMGUI_USE_WCHAR32 # characters beyond U+FFFF (emoji) in the code editor
    IMGUI_ENABLE_FREETYPE # fonts rasterised by FreeType instead of stb_truetype
    $<$<CONFIG:Release>:IMGUI_DISABLE_DEBUG_TOOLS>)
target_link_libraries(b2op_imgui PUBLIC b2op_sdl PRIVATE b2op_freetype)

# LVGL draws the scene preview: the release the firmware uses, with the firmware's lv_conf.h
# changed only for the PC (lvgl_conf/lv_conf.h, checked by scripts/check-lvgl-conf.mjs). Its own
# build files add demos, examples and a ThorVG build; all .c files are enough, those of options
# that are off compile to nothing.
file(GLOB_RECURSE _lvgl_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/lvgl/src/*.c")
add_library(b2op_lvgl STATIC ${_lvgl_sources})
add_library(b2op::lvgl ALIAS b2op_lvgl)
target_include_directories(b2op_lvgl SYSTEM PUBLIC lvgl lvgl_conf)
target_compile_definitions(b2op_lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
set_target_properties(b2op_lvgl PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
if(NOT MSVC)
    target_compile_options(b2op_lvgl PRIVATE -w)
endif()
# LVGL relies on signed overflow wrapping (e.g. charts with empty points), as it does on the hub.
# Memory errors are still found in it.
if(B2OP_SANITIZE MATCHES "undefined")
    target_compile_options(b2op_lvgl PRIVATE -fno-sanitize=undefined)
endif()
target_link_libraries(b2op_lvgl PUBLIC $<$<NOT:$<BOOL:${WIN32}>>:m>)

# miniz for zip files. Its own build files generate one header and install things; the four
# sources are all we need.
add_library(b2op_miniz STATIC miniz/miniz.c miniz/miniz_tdef.c miniz/miniz_tinfl.c miniz/miniz_zip.c)
add_library(b2op::miniz ALIAS b2op_miniz)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/miniz/miniz_export.h" "#pragma once\n#define MINIZ_EXPORT\n")
target_include_directories(b2op_miniz SYSTEM PUBLIC miniz "${CMAKE_CURRENT_BINARY_DIR}/miniz")
# Only what zip files need: no time functions, no zlib names that could clash.
target_compile_definitions(b2op_miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES MINIZ_NO_TIME)

# md4c parses Markdown for the documentation. One file is all of it.
add_library(b2op_md4c STATIC md4c/src/md4c.c)
add_library(b2op::md4c ALIAS b2op_md4c)
target_include_directories(b2op_md4c SYSTEM PUBLIC md4c/src)

# stb_image: PNG, JPEG, GIF and BMP for the image viewer. Its implementation is compiled here,
# away from our warnings.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stb/stb_image.c"
    "#define STB_IMAGE_IMPLEMENTATION\n#define STBI_ONLY_PNG\n#define STBI_ONLY_JPEG\n#define STBI_ONLY_GIF\n"
    "#define STBI_ONLY_BMP\n#include <stb_image.h>\n")
add_library(b2op_stb_image STATIC "${CMAKE_CURRENT_BINARY_DIR}/stb/stb_image.c")
add_library(b2op::stb_image ALIAS b2op_stb_image)
target_include_directories(b2op_stb_image SYSTEM PUBLIC stb)
target_compile_definitions(b2op_stb_image PUBLIC STBI_NO_STDIO)

# stb_image_write: PNG files (pictures of the hub's screen).
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stb/stb_image_write.c"
    "#define STB_IMAGE_WRITE_IMPLEMENTATION\n#include <stb_image_write.h>\n")
add_library(b2op_stb_image_write STATIC "${CMAKE_CURRENT_BINARY_DIR}/stb/stb_image_write.c")
add_library(b2op::stb_image_write ALIAS b2op_stb_image_write)
target_include_directories(b2op_stb_image_write SYSTEM PUBLIC stb)
target_compile_definitions(b2op_stb_image_write PUBLIC STBI_WRITE_NO_STDIO)

# ImGuiColorTextEdit, the code editor widget. Its sources are copied into the build tree and
# our changes, patches/ImGuiColorTextEdit/*.patch, applied there: the submodule stays as it is
# upstream. Only the code editor (src/ui/editor) uses it.
set(_te_src "${CMAKE_CURRENT_SOURCE_DIR}/ImGuiColorTextEdit")
set(_te_dir "${CMAKE_CURRENT_BINARY_DIR}/ImGuiColorTextEdit")
if(NOT EXISTS "${_te_src}/TextEditor.cpp")
    message(FATAL_ERROR "desktop/third_party/ImGuiColorTextEdit is empty. Run: git submodule update --init --depth 1")
endif()
file(GLOB _te_patches CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/patches/ImGuiColorTextEdit/*.patch")
list(SORT _te_patches)
set(_te_inputs "${_te_src}/TextEditor.h" "${_te_src}/TextEditor.cpp" "${_te_src}/TextEditorLanguages.h" ${_te_patches})
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_te_inputs})
set(_te_stamp "")
foreach(_f IN LISTS _te_inputs)
    file(SHA256 "${_f}" _h)
    string(APPEND _te_stamp "${_h}\n")
endforeach()
if(NOT EXISTS "${_te_dir}/stamp.txt" OR NOT EXISTS "${_te_dir}/TextEditor.cpp")
    set(_te_old "")
else()
    file(READ "${_te_dir}/stamp.txt" _te_old)
endif()
if(NOT _te_old STREQUAL _te_stamp)
    file(REMOVE_RECURSE "${_te_dir}")
    file(COPY "${_te_src}/TextEditor.h" "${_te_src}/TextEditor.cpp" "${_te_src}/TextEditorLanguages.h"
        DESTINATION "${_te_dir}")
    find_program(B2OP_GIT git)
    find_program(B2OP_PATCH patch)
    foreach(_p IN LISTS _te_patches)
        if(B2OP_GIT)
            execute_process(COMMAND "${B2OP_GIT}" apply -p1 --whitespace=nowarn "${_p}"
                WORKING_DIRECTORY "${_te_dir}" RESULT_VARIABLE _rc ERROR_VARIABLE _err)
        elseif(B2OP_PATCH)
            execute_process(COMMAND "${B2OP_PATCH}" -p1 -i "${_p}"
                WORKING_DIRECTORY "${_te_dir}" RESULT_VARIABLE _rc ERROR_VARIABLE _err)
        else()
            message(FATAL_ERROR "Neither git nor patch was found: needed to patch ImGuiColorTextEdit.")
        endif()
        if(NOT _rc EQUAL 0)
            file(REMOVE_RECURSE "${_te_dir}")
            message(FATAL_ERROR "Patch ${_p} does not apply to ImGuiColorTextEdit:\n${_err}")
        endif()
    endforeach()
    file(WRITE "${_te_dir}/stamp.txt" "${_te_stamp}")
endif()
add_library(b2op_texteditor STATIC "${_te_dir}/TextEditor.cpp")
add_library(b2op::texteditor ALIAS b2op_texteditor)
target_include_directories(b2op_texteditor SYSTEM PUBLIC "${_te_dir}")
target_link_libraries(b2op_texteditor PUBLIC b2op_imgui)
unset(_te_src)
unset(_te_dir)
