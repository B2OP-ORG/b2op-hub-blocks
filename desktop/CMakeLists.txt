cmake_minimum_required(VERSION 3.25) # what Debian 12, the AppImage build container, ships

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Version) # B2OP_VERSION from ../package.json

project(b2op-hub-editor
    VERSION ${B2OP_VERSION_CORE}
    DESCRIPTION "Program B2OP hubs with blocks or Python"
    HOMEPAGE_URL "https://github.com/B2OP-ORG/b2op-hub-blocks"
    LANGUAGES C CXX)

if(WIN32)
    enable_language(RC)
    set(B2OP_SYSTEM_DEPS_DEFAULT OFF)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(B2OP_SYSTEM_DEPS_DEFAULT ON)
else()
    message(FATAL_ERROR "Only Linux and Windows are supported, not ${CMAKE_SYSTEM_NAME}.")
endif()

option(B2OP_SYSTEM_DEPS "Use the system's SDL3 and FreeType instead of building them from the submodules" ${B2OP_SYSTEM_DEPS_DEFAULT})
option(B2OP_BUNDLE_TOOLS "Put external programs into the package" OFF)
option(B2OP_BUILD_TESTS "Build the unit tests" ON)
option(B2OP_WERROR "Treat warnings as errors" OFF)
set(B2OP_SANITIZE "" CACHE STRING "Sanitizers for the whole build, e.g. address,undefined")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # no C++ modules here
set(CMAKE_INSTALL_MESSAGE NEVER)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Binaries in bin/, staged resources next to them: the build tree has the layout of an
# installation, so the program finds its data without special cases for developers.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
# No Visual C++ redistributable needed on the user's computer.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

if(B2OP_SANITIZE)
    add_compile_options("-fsanitize=${B2OP_SANITIZE}" -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options("-fsanitize=${B2OP_SANITIZE}")
endif()

if(MINGW)
    # libstdc++, libgcc and winpthread go into the executable: no DLLs to ship.
    add_link_options(-static)
endif()

include(InstallLayout)
include(Warnings)
include(Modules)

add_subdirectory(third_party)
add_subdirectory(src/base)
add_subdirectory(src/i18n)
add_subdirectory(src/settings)
add_subdirectory(src/undo)
add_subdirectory(src/project)
add_subdirectory(src/python)
add_subdirectory(src/docs)
add_subdirectory(src/blocks)
add_subdirectory(src/imaging)
add_subdirectory(src/remote)
add_subdirectory(src/scene)
add_subdirectory(src/preview)
add_subdirectory(src/programs)
add_subdirectory(src/lsp)
add_subdirectory(src/device)
add_subdirectory(src/run)
add_subdirectory(src/setup)
add_subdirectory(src/live)
add_subdirectory(src/firmware)
add_subdirectory(src/hwtest)
add_subdirectory(src/ui)
add_subdirectory(src/app)

if(B2OP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

include(Resources)
include(LanguageServer)
include(Packaging)
