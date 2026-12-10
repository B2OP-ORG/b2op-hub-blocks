# Pinned submodules, see .gitmodules. EXCLUDE_FROM_ALL builds only what we link, and SYSTEM
# keeps their headers out of our warnings.
foreach(_lib fmt json doctest)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_lib}/CMakeLists.txt")
        message(FATAL_ERROR
            "desktop/third_party/${_lib} is empty. Run: git submodule update --init --depth 1")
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
